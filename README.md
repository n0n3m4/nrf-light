# NRF-LIGHT

A battery-powered, dimmable BLE light on a Pro Micro nRF52840 (nice!nano v2
pinout), with a Home Assistant integration. The LEDs run from the board's VCC
pin, and brightness is PWM on the switch behind it.

## Wiring

| Board pin | Connected to |
|---|---|
| VCC | LEDs, each with its series resistor, to GND |
| B+ / B- | LiPo cell |

Nothing else: P0.13, which switches VCC, is on the board (high = on). The nRF
runs from the battery through its own regulator and stays up while VCC is off.

- **Current**: everything goes through the small 3.3 V LDO behind the VCC pin.
  Which one it is depends on the board revision (ME6217, RT9013, TP2028 and
  others have been seen), so look up the marking for its limit, start with a
  modest load and feel it for heat at full brightness.
- **Flash at power-up**: a pull-up on the board keeps VCC on until the firmware
  starts, so the light is fully on for a moment at power-up or reset, and all the
  time in the bootloader.
- **Drain while off**: early boards have a 5.6 kΩ pull-up there, which costs about
  0.7 mA whenever VCC is off; later ones have 10 MΩ
  ([nrfmicro wiki](https://github.com/joric/nrfmicro/wiki/Alternatives)). If an
  "off" light empties its battery in weeks, that resistor is the reason.

## Behaviour

The light keeps its state (on/off, level, effect, calibration) in flash and comes back
in it after a power cut; the first boot is on at full. Below 3.2 V it turns
itself off to spare the cell. It can be turned on again, but only until the
next battery reading, at most a minute later.

It advertises every 400–500 ms, so a command waits about that long plus the time
to connect. There is no pairing: anyone in Bluetooth range can switch it.

## Effects

The light runs these itself, so they need no connection. Pick one in Home
Assistant's effect list or with `light.py effect`; "off" goes back to steady light.

| No. | Effect | What it does |
|---|---|---|
| 1 | Candle, flame model | calm with a slow drift, then a gust makes it jump and ring at 5.7 Hz; fitted to the recording below |
| 2 | Fireplace, flame model | the same model, slower (2.7 Hz, a fire about 30 cm wide) and deeper |
| 3 | Real candle | 24 s of a [recorded candle](https://github.com/cpldcpu/RealCandle) that is blown at now and then, looped |
| 4 | fireRGB | after [AlexGyver's FireFX](https://github.com/AlexGyver/FireFX): a new random target every 100 ms, smoothed; brightness only |
| 5 | WLED Candle | after [WLED](https://github.com/wled/WLED)'s Candle at its default settings: fades between random levels |
| 6 | Flicker LED chip | after the [chip in cheap tea lights](https://github.com/cpldcpu/CandleLEDhack): 16 levels, 14 new ones a second, no smoothing |

The brightness set is the effect's peak. The first three normally sit at half of
it, because a flame also flares up, so the light gets dimmer when they start. Near
level 1 the minimum on-time is most of the light and there is little to see.
Their parameters are in `firmware/src/effects.c`.

## Calibration

The LDO was not made to be PWMed: it takes a while to start, and its output
capacitor keeps the LEDs lit for a while after it stops. Two settings adapt the
dimming to the actual board and LEDs. Set them in Home Assistant or with
`light.py cal`; the light saves them.

1. Set the lowest brightness, with no effect (`light.py effect 0`, then `light.py level 1`).
2. Raise **Minimum on-time** (default 50 µs) until the LEDs just light, steadily.
3. If the low end is too bright even at 0 µs, or all levels look alike, lower
   **PWM frequency** (default 250 Hz). If it flickers, raise it.

## Home Assistant integration

Install with [HACS](https://hacs.xyz): *HACS → ⋮ → Custom repositories*, add
`https://github.com/n0n3m4/nrf-light` as an *Integration*, install
**BLE Light**, restart. Or copy `custom_components/nrf_light` into the
`custom_components` folder of your configuration. Each light is discovered over
Bluetooth (a local adapter or an ESPHome Bluetooth proxy) as its own device;
otherwise add it from *Settings → Devices & services → Add integration → BLE Light*.

| Entity | What it is |
|---|---|
| Light | On/off, brightness and [effect](#effects); turning on without a brightness or an effect restores the last one |
| Battery, Battery voltage (sensor) | % (Meshtastic's LiPo open-circuit table) and mV; both read low while the LEDs are lit |
| PWM frequency, Minimum on-time (number) | See [Calibration](#calibration) |

State comes from passive adverts; Home Assistant connects only to write a
command. A command that cannot be delivered fails with an error.

## Build and flash

nRF Connect SDK v3.3.0 in `~/ncs/v3.3.0`.

```sh
firmware/build.sh                    # release, USB off -> firmware/light.uf2
firmware/build.sh debug              # printk on USB CDC ACM -> firmware/light-debug.uf2 (keeps HFXO on,
                                     # not for current measurements)
firmware/build.sh [debug] --pristine # after touching Kconfig or the devicetree
firmware/flash.sh [debug]            # double-tap RST first
```

## Bench client

```sh
pip install -r firmware/tools/requirements.txt
python firmware/tools/light.py scan
python firmware/tools/light.py on             # or off
python firmware/tools/light.py level 40       # 1-255
python firmware/tools/light.py effect 1       # 0 = none; --help lists them
python firmware/tools/light.py cal 250 50     # Hz, µs
python firmware/tools/light.py bootloader     # then flash.sh; plug USB in first
python custom_components/nrf_light/protocol.py   # protocol self-check, no radio
cc -DSELFTEST -o /tmp/effects firmware/src/effects.c -lm && /tmp/effects   # effects self-check
```

## Protocol

Little-endian. **Advertising**: manufacturer data, with the magic `'L' 'T'`
(0x544C) in the company ID slot.

| Offset | Type | Field |
|---|---|---|
| 0 | 2×u8 | magic `'L' 'T'` |
| 2 | u8 | flags: bit 0 = on; bits 1–4 = [effect](#effects), 0 = none, kept while off; bit 7 = unknown layout, clients ignore the advert |
| 3 | u8 | level, 1–255, kept while off |
| 4 | u16 | PWM frequency, Hz |
| 6 | u16 | minimum on-time, µs |
| 8 | u16 | battery, mV |

**GATT**: service `ddfa0000-ae0b-483c-a178-3ed5474528a7`, characteristic
`ddfa0001-…` CTRL, write with response:

| Value | Effect |
|---|---|
| `[0x01, on, level]` | on = 0 or 1; level 0 keeps the current one; the effect stays |
| `[0x01, on, level, effect]` | the same, and sets the effect: 0 = none, 1–6 |
| `[0x20]` | reboot into the UF2 bootloader, as a double-tap on RST does |
| `[0x30, hz u16, min_on u16]` | calibration: 100–2000 Hz, min_on shorter than the period |

Anything else gets ATT error 0x13. A client idle for 10 s is disconnected.

On-time per PWM period is `min_on + (period - min_on) × (level / 255)² × effect`,
where effect is 1 without one and otherwise a new value from 0 to 1 every 20 ms. A
full period is constantly on.
