// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The backlight ramp (core/ui/backlight_ramp): the levels on the way and their timing, a ramp turned back in the
// middle without a jump, a wrapping clock, and 0 ms meaning one step as before the ramp
#include <stdio.h>
#include <stdlib.h>
#include "ui/backlight_ramp.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	bl_ramp_t r = { 0 };

	// 0 ms: the level is the target at once, nothing runs
	bl_ramp_start(&r, 100, 0, 1000, 0);
	CHECK(!r.active && bl_ramp_level(&r, 1000) == 0);

	// no change: nothing runs
	bl_ramp_start(&r, 40, 40, 1000, 300);
	CHECK(!r.active && bl_ramp_level(&r, 1000) == 40);

	// 100 to 0 over 300 ms: linear, monotonic, never below the target, ends exactly on time
	bl_ramp_start(&r, 100, 0, 5000, 300);
	CHECK(r.active && r.level == 100);
	CHECK(bl_ramp_level(&r, 5000) == 100);
	CHECK(bl_ramp_level(&r, 5150) == 50);
	CHECK(bl_ramp_level(&r, 5299) > 0 && r.active);
	CHECK(bl_ramp_level(&r, 5300) == 0 && !r.active);
	CHECK(bl_ramp_level(&r, 9999) == 0);

	// at the UI's tick each step is small: no step larger than 100 * tick / ms (+1 for rounding)
	bl_ramp_start(&r, 100, 0, 0, 300);
	uint8_t prev = 100, max_step = 0;
	int ticks = 0;
	for (uint32_t t = 0; r.active; t += BL_RAMP_TICK_MS, ticks++) {
		uint8_t l = bl_ramp_level(&r, t);
		CHECK(l <= prev);
		if (prev - l > max_step)
			max_step = (uint8_t)(prev - l);
		prev = l;
	}
	CHECK(prev == 0 && ticks == 300 / BL_RAMP_TICK_MS + 1);
	CHECK(max_step <= 100u * BL_RAMP_TICK_MS / 300u + 1u);

	// upward: 10 to 80
	bl_ramp_start(&r, 10, 80, 0, 200);
	CHECK(bl_ramp_level(&r, 100) == 45);
	CHECK(bl_ramp_level(&r, 200) == 80 && !r.active);

	// interrupted: a change in the middle starts from the level reached, not from the old start or the new target
	bl_ramp_start(&r, 100, 0, 0, 300);
	CHECK(bl_ramp_level(&r, 150) == 50);
	bl_ramp_start(&r, 0 /* the caller's stale idea of the level */, 100, 150, 300);
	CHECK(r.active && r.from == 50 && bl_ramp_level(&r, 150) == 50);
	CHECK(bl_ramp_level(&r, 300) == 75);
	CHECK(bl_ramp_level(&r, 450) == 100 && !r.active);

	// turned back to where it already is: ends at once
	bl_ramp_start(&r, 100, 0, 0, 300);
	(void)bl_ramp_level(&r, 150);
	bl_ramp_start(&r, 0, 50, 150, 300);
	CHECK(!r.active && r.level == 50);

	// interrupted by a 0 ms change: jumps to the target, as before the ramp
	bl_ramp_start(&r, 100, 0, 0, 300);
	(void)bl_ramp_level(&r, 100);
	bl_ramp_start(&r, 0, 30, 100, 0);
	CHECK(!r.active && bl_ramp_level(&r, 100) == 30);

	// the millisecond clock wraps in the middle of a ramp
	bl_ramp_start(&r, 100, 0, 0xFFFFFF00u, 512);
	CHECK(bl_ramp_level(&r, 0xFFFFFF00u + 256u) == 50);
	CHECK(bl_ramp_level(&r, 0x00000100u) == 0 && !r.active);

	if (failures) {
		printf("backlightRampTest: %d failures\n", failures);
		return EXIT_FAILURE;
	}
	printf("backlightRampTest: ok\n");
	return 0;
}
