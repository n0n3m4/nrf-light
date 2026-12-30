// Fire and candle effects. Each one is a function called once per frame that
// returns linear light, 1 = the level the light is set to.
//
// Self-check, on the host:
//   cc -DSELFTEST -o /tmp/effects firmware/src/effects.c -lm && /tmp/effects

#include "effects.h"

#include <math.h>
#include <stdlib.h>

#ifdef SELFTEST
static uint32_t sys_rand32_get(void)
{
  return (uint32_t)random() << 16 ^ (uint32_t)random();
}
#else
#include <zephyr/random/random.h>
#endif

// A flame flares above its normal light as well as dipping below it, so normal
// has to leave headroom.
#define NORMAL 0.5f
#define DT (EFFECT_FRAME_MS / 1000.0f)
#define TWO_PI 6.2831853f

static int rnd(uint32_t n)  // 0 to n-1
{
  return (int)(((uint64_t)sys_rand32_get() * n) >> 32);
}

static float uniform(void)  // 0 to just below 1
{
  return (sys_rand32_get() >> 8) * 0x1p-24f;
}

static float gauss(void)
{
  return sqrtf(-2 * logf(1 - uniform())) * cosf(TWO_PI * uniform());
}

// --- flame model ------------------------------------------------------------------

// Log brightness is a slow drift plus a damped oscillator, and random gusts that
// die away shake both. The candle is fitted to the recording below. The fireplace
// is slower because flames flicker at about 1.5 / sqrt(width in m) Hz, 2.7 for
// 30 cm; its depth and gusts are set by eye.
struct flame
{
  float hz, damping;       // of the oscillator
  float depth;             // of the whole effect
  float gust_every, gust;  // s between gusts, s a gust takes to fade
  float ring;              // how hard a gust shakes the oscillator
  float calm, blown;       // drift without a gust, and what a full one adds
  float settle;            // s the drift takes to come back
  float x, v, drift, wind;
};

static struct flame s_candle = {.hz = 5.7f, .damping = 0.12f, .depth = 1, .gust_every = 3.7f,
                                .gust = 1.72f, .ring = 0.6f, .calm = 0.0163f, .blown = 0.5f,
                                .settle = 0.3f};
static struct flame s_fireplace = {.hz = 2.7f, .damping = 0.15f, .depth = 1.5f, .gust_every = 1.5f,
                                   .gust = 2.5f, .ring = 0.35f, .calm = 0.06f, .blown = 0.3f,
                                   .settle = 0.6f};

static float flame(struct flame *f)
{
  const float w = TWO_PI * f->hz;
  const float sqrt_dt = sqrtf(DT);
  if (uniform() < DT / f->gust_every)
  {
    f->wind = fmaxf(f->wind, 0.3f + 0.7f * uniform());
  }
  f->wind -= f->wind * DT / f->gust;
  f->v += (-w * w * f->x - 2 * f->damping * w * f->v) * DT + f->wind * f->ring * w * sqrt_dt * gauss();
  f->x += f->v * DT;
  f->drift += -f->drift * DT / f->settle + (f->calm + f->wind * f->blown) * sqrt_dt * gauss();
  return NORMAL * expf(f->depth * (f->x + f->drift));
}

// --- recording --------------------------------------------------------------------

// A real candle in front of a photodiode, blown at now and then: 24 s of
// github.com/cpldcpu/RealCandle, resampled to our frames, in % of its median.
static const uint8_t CANDLE[] = {
    100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 99, 99, 99, 99, 99, 99, 100, 100, 100, 100,
    100, 100, 100, 100, 100, 100, 100, 100, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98,
    98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98,
    98, 98, 98, 98, 98, 98, 99, 99, 99, 99, 99, 99, 99, 99, 99, 98, 98, 98, 98, 97, 96, 95, 92,
    90, 87, 86, 86, 89, 95, 102, 106, 111, 117, 122, 122, 116, 109, 104, 101, 98, 97, 98, 99, 100,
    103, 108, 114, 118, 113, 109, 112, 119, 127, 123, 111, 105, 106, 107, 106, 103, 96, 88, 78,
    71, 68, 71, 83, 108, 154, 199, 209, 173, 122, 106, 112, 128, 146, 152, 138, 117, 102, 98, 103,
    116, 132, 150, 164, 170, 143, 103, 87, 79, 82, 92, 108, 124, 140, 151, 153, 136, 109, 96, 96,
    103, 111, 116, 118, 118, 117, 116, 116, 116, 117, 116, 111, 106, 103, 102, 101, 99, 97, 94,
    91, 90, 89, 91, 92, 92, 89, 87, 88, 91, 95, 99, 101, 102, 103, 105, 111, 115, 115, 111, 107,
    107, 109, 111, 113, 115, 114, 112, 108, 106, 107, 112, 117, 119, 116, 106, 100, 103, 110, 112,
    108, 103, 102, 104, 106, 106, 104, 102, 102, 102, 102, 101, 100, 99, 98, 97, 96, 96, 95, 94,
    94, 93, 93, 92, 92, 92, 92, 91, 91, 92, 92, 93, 94, 95, 95, 95, 96, 96, 97, 97, 97, 97, 97,
    97, 97, 98, 98, 98, 98, 98, 98, 98, 99, 99, 99, 99, 99, 99, 100, 100, 100, 100, 100, 101, 101,
    101, 101, 101, 101, 101, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100,
    100, 100, 99, 99, 99, 99, 99, 99, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 98, 99, 99, 99,
    99, 100, 100, 100, 101, 101, 102, 102, 102, 103, 103, 103, 103, 103, 103, 103, 103, 103, 102,
    102, 102, 101, 101, 101, 101, 100, 100, 100, 100, 100, 100, 100, 99, 99, 99, 99, 98, 98, 98,
    98, 98, 98, 98, 98, 98, 98, 98, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    100, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100,
    100, 100, 100, 100, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 99, 100, 100, 100, 100,
    100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100,
    100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 99, 99,
    99, 99, 98, 98, 97, 96, 95, 93, 91, 90, 88, 87, 87, 87, 87, 88, 90, 94, 100, 108, 113, 114,
    117, 124, 132, 134, 126, 114, 101, 96, 105, 120, 125, 121, 119, 115, 100, 92, 97, 102, 105,
    113, 127, 135, 133, 135, 145, 158, 166, 165, 156, 146, 139, 134, 128, 119, 107, 97, 94, 97,
    102, 105, 105, 101, 95, 91, 91, 94, 98, 103, 108, 112, 113, 112, 111, 110, 109, 108, 108, 110,
    112, 115, 118, 121, 124, 125, 124, 123, 119, 116, 115, 115, 116, 118, 121, 123, 124, 123, 118,
    111, 104, 100, 100, 105, 111, 115, 117, 116, 114, 109, 103, 99, 98, 101, 106, 112, 115, 116,
    115, 110, 103, 98, 97, 100, 106, 112, 116, 116, 114, 108, 101, 96, 96, 101, 109, 115, 119,
    118, 114, 107, 100, 96, 98, 104, 111, 116, 117, 116, 112, 106, 101, 99, 101, 106, 113, 117,
    117, 115, 112, 107, 103, 102, 104, 110, 115, 118, 118, 115, 110, 106, 103, 103, 106, 112, 116,
    117, 115, 110, 105, 102, 102, 105, 110, 114, 115, 112, 108, 104, 102, 103, 106, 110, 113, 112,
    110, 106, 104, 103, 104, 107, 109, 111, 109, 107, 105, 103, 102, 103, 105, 107, 107, 106, 104,
    103, 102, 102, 103, 105, 106, 105, 104, 102, 101, 101, 101, 103, 103, 103, 102, 101, 100, 100,
    101, 101, 102, 102, 101, 101, 100, 100, 100, 100, 100, 101, 100, 100, 100, 100, 99, 100, 100,
    100, 100, 99, 99, 99, 99, 99, 99, 99, 99, 99, 100, 100, 100, 100, 100, 100, 100, 100, 100,
    100, 100, 99, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 101,
    101, 101, 101, 101, 101, 101, 101, 101, 101, 101, 101, 101, 101, 101, 100, 100, 100, 99, 98,
    98, 98, 98, 98, 98, 99, 100, 101, 101, 101, 101, 101, 101, 100, 100, 100, 100, 100, 99, 99,
    99, 99, 99, 99, 99, 99, 99, 100, 99, 99, 99, 99, 99, 99, 99, 99, 98, 98, 98, 98, 98, 97, 97,
    97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 97, 96, 96, 96, 96, 95, 94,
    92, 89, 87, 84, 82, 86, 98, 115, 134, 139, 122, 104, 97, 99, 107, 110, 99, 89, 92, 101, 107,
    104, 98, 96, 97, 98, 101, 107, 113, 114, 109, 102, 99, 101, 109, 118, 121, 113, 102, 99, 104,
    114, 123, 121, 108, 99, 102, 112, 121, 120, 107, 98, 102, 112, 120, 115, 101, 97, 104, 114,
    118, 108, 97, 98, 108, 116, 115, 103, 97, 102, 110, 115, 110, 102, 100, 104, 109, 110, 107,
    104, 104, 105, 107, 106, 105, 105, 106, 107, 107, 106, 106, 106, 106, 106, 105, 105, 105, 105,
    104, 104, 103, 103, 103, 103, 102, 101, 101, 100, 100, 100, 100, 99, 99, 99, 98, 98, 98, 97,
    97, 97, 97, 97, 96, 96, 96, 96, 96, 96, 96, 96, 96, 96, 96, 96, 96, 95, 96, 96, 96, 96, 96,
    96, 95, 95, 95, 95, 95, 95, 95,
};
_Static_assert(EFFECT_FRAME_MS == 20, "CANDLE is sampled at 50 Hz");

static float recording(void)
{
  static unsigned i;
  i = (i + 1) % sizeof(CANDLE);
  return NORMAL * CANDLE[i] / 100;
}

// --- other projects' effects --------------------------------------------------------

// fireRGB of github.com/AlexGyver/FireFX, brightness only: a new random target
// every 100 ms, smoothed.
static float fire_rgb(void)
{
  static float value = 45;
  static int target = 5;
  static unsigned frame;
  if (frame++ % (100 / EFFECT_FRAME_MS) == 0)
  {
    target = rnd(10);
  }
  value += (target * 10 - value) * 0.15f;
  return (80 + (value - 20) * (255 - 80) / (60 - 20)) / 255;
}

// WLED's Candle at its default speed 96 and intensity 224: straight fades
// between random levels, stepped every 23.8 ms.
static float wled_candle(void)
{
  static int level = 128, target = 131, step = 1;
  static unsigned time;  // 0.1 ms
  for (time += EFFECT_FRAME_MS * 10; time >= 238; time -= 238)
  {
    const int dir = target > level ? 1 : -1;
    level += dir * step;
    if ((target - level) * dir > 0)
    {
      continue;
    }
    level = level < 0 ? 0 : level > 255 ? 255 : level;
    target = rnd(112) + rnd(112);
    if (target < 56)
    {
      target = 56 + rnd(112);
    }
    target += 31;
    step = abs(target - level) >> 3;
    step = step < 1 ? 1 : step;
  }
  return level / 255.0f;
}

// The chip in "flickering candle" LEDs, after github.com/cpldcpu/CandleLEDhack:
// 16 levels, a new one every 32 cycles of its 440 Hz PWM, half of them full on.
static float led_chip(void)
{
  static int level = 15;
  static unsigned time_us;
  time_us += EFFECT_FRAME_MS * 1000;
  if (time_us >= 72727)
  {
    time_us -= 72727;
    int r = rnd(32);
    for (int i = 0; i < 3 && (r & 0x0c) == 0; i++)
    {
      r = rnd(32);
    }
    level = r > 15 ? 15 : r;
  }
  return (level + 1) / 16.0f;
}

uint16_t effect_next(uint8_t effect)
{
  float light = 1;
  switch (effect)
  {
    case 1: light = flame(&s_candle); break;
    case 2: light = flame(&s_fireplace); break;
    case 3: light = recording(); break;
    case 4: light = fire_rgb(); break;
    case 5: light = wled_candle(); break;
    case 6: light = led_chip(); break;
  }
  return (uint16_t)(fminf(fmaxf(light, 0), 1) * UINT16_MAX);
}

#ifdef SELFTEST
#include <assert.h>
#include <stdio.h>

// Mean and relative swing (standard deviation / mean) over 5.5 hours, against
// the same effects on the page they were chosen on.
int main(void)
{
  static const struct { float mean, swing; } want[] = {
      {0.50f, 0.079f}, {0.51f, 0.19f}, {0.52f, 0.106f}, {0.71f, 0.33f}, {0.59f, 0.21f}, {0.82f, 0.28f}};
  _Static_assert(sizeof(want) / sizeof(want[0]) == EFFECT_COUNT, "one per effect");
  for (int e = 1; e <= EFFECT_COUNT; e++)
  {
    enum { N = 1000000 };
    double sum = 0, sq = 0;
    for (int i = 0; i < N; i++)
    {
      const double y = effect_next(e) / 65535.0;
      sum += y;
      sq += y * y;
    }
    const double mean = sum / N, swing = sqrt(sq / N - mean * mean) / mean;
    printf("%d: mean %.2f, swing %.1f%%\n", e, mean, swing * 100);
    assert(fabs(mean - want[e - 1].mean) < 0.03 && fabs(swing - want[e - 1].swing) < 0.015);
  }
  assert(effect_next(0) == UINT16_MAX && effect_next(EFFECT_COUNT + 1) == UINT16_MAX);
  puts("ok");
  return 0;
}
#endif
