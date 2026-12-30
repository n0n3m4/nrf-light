// Battery-powered BLE light on a Pro Micro nRF52840.
//
// The LEDs sit on the board's VCC pin. A GPIO only gives 10-15 mA, so the light
// is dimmed by PWMing P0.13, the enable of the LDO behind that pin. State goes
// out in the advertising data so Home Assistant can follow it passively; a
// client connects only to write a command to CTRL.
//
// Callbacks only queue a command and give s_event; main() alone touches the
// light, the flash and advertising.

#include <zephyr/bluetooth/bluetooth.h>
#include <zephyr/bluetooth/conn.h>
#include <zephyr/bluetooth/gatt.h>
#include <zephyr/bluetooth/uuid.h>
#include <zephyr/drivers/adc.h>
#include <zephyr/drivers/flash.h>
#include <zephyr/drivers/pwm.h>
#include <zephyr/fs/nvs.h>
#include <zephyr/kernel.h>
#include <zephyr/storage/flash_map.h>
#include <zephyr/sys/atomic.h>
#include <zephyr/sys/byteorder.h>
#include <zephyr/sys/printk.h>
#include <zephyr/sys/reboot.h>

#include "effects.h"

// --- knobs -----------------------------------------------------------------------

// First-boot calibration; CTRL OP_CAL replaces it at runtime and it is saved.
// The LDO takes a while to start after its enable rises, and its output
// capacitor holds the LEDs up a while after it falls. DEFAULT_HZ: lower is more
// linear, higher flickers less. DEFAULT_MIN_ON_US: added to every pulse, so level 1 is
// the dimmest visible light instead of a pulse the LDO never answers.
#define DEFAULT_HZ 250
#define DEFAULT_MIN_ON_US 50
#define PWM_HZ_MIN 100
#define PWM_HZ_MAX 2000

// Advertising, in 0.625 ms units: 400-500 ms. How long a command waits for the
// next advert, against ~25 uC per event (~50 uA on average).
#define ADV_MIN 640
#define ADV_MAX 800

#define BATTERY_PERIOD_MS (60 * 1000)
// The light turns itself off below this, so a forgotten one does not
// deep-discharge the cell. Read with the LEDs lit, so it includes their sag.
#define LOW_BATT_MV 3200

// A client that connects and stalls would otherwise keep adverts off for good.
#define SESSION_TIMEOUT_MS 10000
#define DISCONNECT_GRACE_MS 5000
// Last resort, so the light can never go silent until someone presses RST: it
// reboots (into its saved state) after this long without advertising, without a
// live session, or without main() looping at all.
#define UNHEALTHY_MAX_MS 30000
// main() wakes at least this often to stamp s_healthy.
#define LOOP_MAX_MS 10000

// --- protocol: README.md, custom_components/nrf_light/protocol.py ------------------

// [OP_LIGHT, on, level] or [OP_LIGHT, on, level, effect]. Level 0 keeps the
// current one, and so does leaving out the effect; effect 0 is none.
#define OP_LIGHT 0x01
#define EFFECT_KEEP 0xff
// [OP_BOOTLOADER] reboots into the Adafruit UF2 bootloader, the same as a
// double-tap on RST, to reflash without opening the case. The bootloader picks
// the mode from GPREGRET after a soft reset; 0x57 is its DFU_MAGIC_UF2_RESET.
#define OP_BOOTLOADER 0x20
#define GPREGRET_UF2 0x57
// [OP_CAL, hz u16, min_on_us u16]
#define OP_CAL 0x30

// --- state -------------------------------------------------------------------------

// Saved to flash as is; add new fields at the end, see light_load().
struct light
{
  uint8_t on;
  uint8_t level;  // 1-255, kept while off
  uint16_t hz;
  uint16_t min_on_us;
  uint8_t effect;  // 0-EFFECT_COUNT, kept while off
  uint8_t reserved;
};
BUILD_ASSERT(sizeof(struct light) == 8);
BUILD_ASSERT(EFFECT_COUNT < 16);  // four bits in the advert

// Main-thread only; CTRL writes reach it through s_cmds.
static struct light s_light = {.on = 1, .level = 255, .hz = DEFAULT_HZ, .min_on_us = DEFAULT_MIN_ON_US};
static uint16_t s_batt_mv;

struct cmd
{
  uint8_t op;
  uint8_t on, level, effect;  // OP_LIGHT
  uint16_t hz, min_on_us;     // OP_CAL
};
K_MSGQ_DEFINE(s_cmds, sizeof(struct cmd), 4, 4);
static K_SEM_DEFINE(s_event, 0, 1);

// The minimum on-time has to fit in the period.
static bool cal_ok(uint32_t hz, uint32_t min_on_us)
{
  return hz >= PWM_HZ_MIN && hz <= PWM_HZ_MAX && min_on_us * hz < USEC_PER_SEC;
}

// --- light -------------------------------------------------------------------------

static const struct pwm_dt_spec s_vcc = PWM_DT_SPEC_GET(DT_PATH(zephyr_user));

// Squared, because the eye is far more sensitive at the low end. Level 255 is
// the whole period and off is 0; the driver stops the PWM for both. An effect
// takes its next frame here and scales the light linearly.
static void light_apply(void)
{
  const uint32_t period = NSEC_PER_SEC / s_light.hz;
  const uint32_t min_on = s_light.min_on_us * NSEC_PER_USEC;
  const uint32_t sq = s_light.level * s_light.level;
  const uint64_t full = (uint64_t)(period - min_on) * sq / (255 * 255);
  const uint32_t pulse =
      s_light.on ? min_on + (uint32_t)(full * effect_next(s_light.effect) / UINT16_MAX) : 0;
  const int err = pwm_set(s_vcc.dev, s_vcc.channel, period, pulse, s_vcc.flags);
  if (s_light.effect == 0 || err != 0)  // not 50 lines a second
  {
    printk("light on=%u level=%u: %u/%u ns, err %d\n", s_light.on, s_light.level, pulse, period, err);
  }
}

// Waits for s_event, drawing the effect meanwhile.
static void light_wait(int32_t ms)
{
  static int64_t next;
  const int64_t end = k_uptime_get() + ms;
  while (s_light.on && s_light.effect != 0)
  {
    if (k_sem_take(&s_event, K_TIMEOUT_ABS_MS(next)) == 0 || k_uptime_get() >= end)
    {
      return;
    }
    light_apply();
    // Late frames are dropped, not caught up on.
    next = MAX(next + EFFECT_FRAME_MS, k_uptime_get());
  }
  k_sem_take(&s_event, K_MSEC(ms));
}

// --- flash ---------------------------------------------------------------------------

#define NVS_ID_LIGHT 1
static struct nvs_fs s_nvs = {
    .flash_device = FIXED_PARTITION_DEVICE(storage_partition),
    .offset = FIXED_PARTITION_OFFSET(storage_partition),
    .sector_size = 4096,
    .sector_count = FIXED_PARTITION_SIZE(storage_partition) / 4096,
};

static void light_load(void)
{
  int err = nvs_mount(&s_nvs);
  if (err != 0)
  {
    // Another firmware's leftovers: start over. Nothing but our state lives here.
    printk("nvs mount failed: %d, erasing\n", err);
    flash_erase(s_nvs.flash_device, s_nvs.offset, FIXED_PARTITION_SIZE(storage_partition));
    err = nvs_mount(&s_nvs);
  }
  // A record from before the effects ends with min_on_us.
  struct light l = {0};
  if (err == 0 &&
      nvs_read(&s_nvs, NVS_ID_LIGHT, &l, sizeof(l)) >= (ssize_t)offsetof(struct light, effect) &&
      l.on <= 1 && l.level != 0 && cal_ok(l.hz, l.min_on_us) && l.effect <= EFFECT_COUNT)
  {
    s_light = l;
  }
}

// NVS spreads the writes over its pages and skips one that changes nothing.
static void light_save(void)
{
  const ssize_t n = nvs_write(&s_nvs, NVS_ID_LIGHT, &s_light, sizeof(s_light));
  if (n < 0)
  {
    printk("save failed: %d\n", (int)n);  // the light still works, it just forgets
  }
}

// --- BLE ----------------------------------------------------------------------------

#define LT_UUID(w16) BT_UUID_128_ENCODE(0xddfa0000u | (w16), 0xae0b, 0x483c, 0xa178, 0x3ed5474528a7)
static const struct bt_uuid_128 s_svc_uuid = BT_UUID_INIT_128(LT_UUID(0x0000));
#define CHR_CTRL BT_UUID_DECLARE_128(LT_UUID(0x0001))

// Manufacturer data: "LT" in the company ID's place is the magic, then the
// state. Layout in README.md.
#define STATE_LEN 8
static uint8_t s_mfg[2 + STATE_LEN] = {'L', 'T'};

static struct bt_conn *s_conn;
static volatile bool s_connected;
static volatile int64_t s_last_activity;
static atomic_t s_adv_lost;  // a connection stopped advertising

static void touch(void)
{
  s_last_activity = k_uptime_get();
  k_sem_give(&s_event);
}

static ssize_t write_ctrl(struct bt_conn *conn, const struct bt_gatt_attr *attr, const void *buf,
                          uint16_t len, uint16_t offset, uint8_t flags)
{
  const uint8_t *p = buf;
  struct cmd c = {0};
  bool ok = false;
  touch();
  if (offset != 0)
  {
    return BT_GATT_ERR(BT_ATT_ERR_INVALID_OFFSET);
  }
  c.op = len > 0 ? p[0] : 0;
  switch (c.op)
  {
    case OP_LIGHT:
      if (len == 3 || len == 4)
      {
        c.on = p[1];
        c.level = p[2];
        c.effect = len == 4 ? p[3] : EFFECT_KEEP;
        ok = c.on <= 1 && (len == 3 || c.effect <= EFFECT_COUNT);
      }
      break;
    case OP_BOOTLOADER:
      ok = len == 1;
      break;
    case OP_CAL:
      if (len == 5)
      {
        c.hz = sys_get_le16(p + 1);
        c.min_on_us = sys_get_le16(p + 3);
        ok = cal_ok(c.hz, c.min_on_us);
      }
      break;
  }
  if (!ok)
  {
    return BT_GATT_ERR(BT_ATT_ERR_VALUE_NOT_ALLOWED);
  }
  if (k_msgq_put(&s_cmds, &c, K_NO_WAIT) != 0)
  {
    return BT_GATT_ERR(BT_ATT_ERR_UNLIKELY);
  }
  k_sem_give(&s_event);
  return len;
}

BT_GATT_SERVICE_DEFINE(s_svc, BT_GATT_PRIMARY_SERVICE(&s_svc_uuid),
                       BT_GATT_CHARACTERISTIC(CHR_CTRL, BT_GATT_CHRC_WRITE, BT_GATT_PERM_WRITE, NULL,
                                              write_ctrl, NULL));

static void on_connected(struct bt_conn *conn, uint8_t err)
{
  // A connectable advert stops on connect, even one that fails: a link lost
  // before the host saw it complete arrives here with err set.
  atomic_set(&s_adv_lost, 1);
  if (err == 0)
  {
    s_conn = bt_conn_ref(conn);
    s_connected = true;
  }
  touch();
}

static void on_disconnected(struct bt_conn *conn, uint8_t reason)
{
  if (s_conn != NULL)
  {
    bt_conn_unref(s_conn);
    s_conn = NULL;
  }
  s_connected = false;
  k_sem_give(&s_event);
}

// The connection object is only free for a new connectable advert from here.
static void on_recycled(void)
{
  k_sem_give(&s_event);
}

BT_CONN_CB_DEFINE(s_conn_cbs) = {
    .connected = on_connected,
    .disconnected = on_disconnected,
    .recycled = on_recycled,
};

static const struct bt_data s_ad[] = {
    BT_DATA_BYTES(BT_DATA_FLAGS, BT_LE_AD_GENERAL | BT_LE_AD_NO_BREDR),
    BT_DATA(BT_DATA_MANUFACTURER_DATA, s_mfg, sizeof(s_mfg)),
    BT_DATA(BT_DATA_NAME_COMPLETE, CONFIG_BT_DEVICE_NAME, sizeof(CONFIG_BT_DEVICE_NAME) - 1),
};
static const struct bt_le_adv_param s_adv_param =
    BT_LE_ADV_PARAM_INIT(BT_LE_ADV_OPT_CONN, ADV_MIN, ADV_MAX, NULL);

static bool s_advertising;  // main-thread only

// Puts the current state on the air.
static void publish(void)
{
  uint8_t *p = &s_mfg[2];
  // Bit 7 stays clear: set, it would mean a different layout.
  p[0] = s_light.on | s_light.effect << 1;
  p[1] = s_light.level;
  sys_put_le16(s_light.hz, p + 2);
  sys_put_le16(s_light.min_on_us, p + 4);
  sys_put_le16(s_batt_mv, p + 6);

  if (atomic_clear(&s_adv_lost) != 0)
  {
    s_advertising = false;
  }
  if (s_connected)
  {
    return;
  }
  // -EAGAIN: the advert stopped behind our back; restart it below.
  if (s_advertising && bt_le_adv_update_data(s_ad, ARRAY_SIZE(s_ad), NULL, 0) != -EAGAIN)
  {
    return;
  }
  bt_le_adv_stop();
  const int err = bt_le_adv_start(&s_adv_param, s_ad, ARRAY_SIZE(s_ad), NULL, 0);
  if (err != 0)
  {
    printk("adv start failed: %d\n", err);  // main() retries within a second
  }
  s_advertising = err == 0;
}

// --- battery -------------------------------------------------------------------------

static const struct adc_dt_spec s_vbat = ADC_DT_SPEC_GET_BY_IDX(DT_PATH(zephyr_user), 0);

static void read_battery(void)
{
  static unsigned s_reads;
  int16_t raw = 0;
  // Offset calibration on the first read and every 10th after: it drifts with
  // temperature, and once a minute would be wasted.
  struct adc_sequence seq = {
      .buffer = &raw, .buffer_size = sizeof(raw), .calibrate = s_reads++ % 10 == 0};
  adc_sequence_init_dt(&s_vbat, &seq);
  if (adc_read_dt(&s_vbat, &seq) != 0)
  {
    return;
  }
  int32_t mv = raw;
  adc_raw_to_millivolts_dt(&s_vbat, &mv);
  s_batt_mv = (uint16_t)CLAMP(mv * 5, 0, UINT16_MAX);  // VDDH/5
}

// --- last resort ---------------------------------------------------------------

static volatile int64_t s_healthy;

// Timer ISR: runs whatever state the threads are in.
static void watchdog(struct k_timer *timer)
{
  if (k_uptime_get() - s_healthy > UNHEALTHY_MAX_MS)
  {
    sys_reboot(SYS_REBOOT_COLD);
  }
}
static K_TIMER_DEFINE(s_watchdog, watchdog, NULL);

// --- main ------------------------------------------------------------------------

static void run_cmd(const struct cmd *c)
{
  switch (c->op)
  {
    case OP_BOOTLOADER:
      printk("rebooting into the UF2 bootloader\n");
      k_msleep(200);  // let the write response reach the client
      NRF_POWER->GPREGRET = GPREGRET_UF2;
      sys_reboot(SYS_REBOOT_COLD);
      break;
    case OP_LIGHT:
      s_light.on = c->on;
      if (c->level != 0)
      {
        s_light.level = c->level;
      }
      if (c->effect != EFFECT_KEEP)
      {
        s_light.effect = c->effect;
      }
      break;
    case OP_CAL:
      s_light.hz = c->hz;
      s_light.min_on_us = c->min_on_us;
      break;
  }
  light_apply();
  light_save();
}

int main(void)
{
  // First of all: the board's pull-up has kept the light fully on until here.
  light_load();
  light_apply();

  adc_channel_setup_dt(&s_vbat);
  const int err = bt_enable(NULL);
  if (err != 0)
  {
    printk("bt_enable failed: %d\n", err);
    return 0;
  }

  s_healthy = k_uptime_get();
  k_timer_start(&s_watchdog, K_MSEC(LOOP_MAX_MS), K_MSEC(LOOP_MAX_MS));
  int64_t next_battery = 0;

  while (true)
  {
    struct cmd c;
    while (k_msgq_get(&s_cmds, &c, K_NO_WAIT) == 0)
    {
      run_cmd(&c);
    }

    const int64_t now = k_uptime_get();
    if (now >= next_battery)
    {
      next_battery = now + BATTERY_PERIOD_MS;
      read_battery();
      // 0: never read.
      if (s_light.on && s_batt_mv != 0 && s_batt_mv < LOW_BATT_MV)
      {
        printk("battery %u mV, off\n", s_batt_mv);
        s_light.on = 0;
        light_apply();
        light_save();
      }
    }

    const int64_t idle = now - s_last_activity;
    if (s_connected && idle > SESSION_TIMEOUT_MS && s_conn != NULL)
    {
      bt_conn_disconnect(s_conn, BT_HCI_ERR_REMOTE_USER_TERM_CONN);
    }
    publish();
    if (s_connected ? idle < SESSION_TIMEOUT_MS + DISCONNECT_GRACE_MS : s_advertising)
    {
      s_healthy = now;
    }

    // An idle session and a failed advert start are looked at every second.
    light_wait(!s_connected && s_advertising ? LOOP_MAX_MS : 1000);
  }
  return 0;
}
