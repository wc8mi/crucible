// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A backlight change spread over time instead of one step (hal_display_t backlight_ramp_ms). On some radios the
// backlight current is large enough that a step from full to off is heard as a click in the speaker; the same change
// in many small steps is not. Pure: the UI task feeds it the time and sets the level it returns.
#ifndef BACKLIGHT_RAMP_H
#define BACKLIGHT_RAMP_H

#include <stdbool.h>
#include <stdint.h>

// How often the UI task steps a ramp that runs (a 300 ms ramp from full to off takes 30 steps)
#define BL_RAMP_TICK_MS	10u

typedef struct {
	uint8_t from, to;	// percent
	uint8_t level;		// percent, the last level returned
	bool active;
	uint16_t ms;
	uint32_t start;
} bl_ramp_t;

// Start a ramp from the level in force to `to`. A ramp that runs is taken from the level it reached, so a change in
// the middle of one turns back without a jump. ms 0, or `to` equal to the level, ends the ramp at `to` at once
void bl_ramp_start(bl_ramp_t *r, uint8_t now_level, uint8_t to, uint32_t now, uint16_t ms);

// The level at time now; the ramp ends (active false) once it reaches `to`
uint8_t bl_ramp_level(bl_ramp_t *r, uint32_t now);

#endif
