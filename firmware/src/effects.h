// Fire and candle effects for a light with a single brightness.
#pragma once

#include <stdint.h>

// Effects are numbered from 1 in the order of README.md's table; 0 is none.
#define EFFECT_COUNT 6
#define EFFECT_FRAME_MS 20

// The effect's light for the next frame, linear, 0-65535 of the set level.
uint16_t effect_next(uint8_t effect);
