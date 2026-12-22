// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV backlight while transmitting (boards/dm32/backlight_dm32.h, item 138): dimmed to 10 % or lower, a lower set
// level kept, the set level back after the transmission, and nothing changed when not transmitting
#include <stdio.h>
#include "../../boards/dm32/backlight_dm32.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	// TX dims to 10 % or lower, whatever the set level
	for (unsigned set = 0; set <= 100; set++)
		CHECK(dm32_bl_level((uint8_t)set, true) <= 10u);
	CHECK(dm32_bl_level(100, true) == 10u);
	CHECK(dm32_bl_level(11, true) == 10u);

	// a lower (or equal) set level is kept, and an off backlight stays off
	CHECK(dm32_bl_level(10, true) == 10u);
	CHECK(dm32_bl_level(5, true) == 5u);
	CHECK(dm32_bl_level(1, true) == 1u);
	CHECK(dm32_bl_level(0, true) == 0u);

	// the set level is back after the transmission, for every level, and the set value itself is never touched
	for (unsigned set = 0; set <= 100; set++) {
		uint8_t s = (uint8_t)set;
		CHECK(dm32_bl_level(s, true) <= s);
		CHECK(dm32_bl_level(s, false) == s);
	}

	// not transmitting: the level is the set one, as before (Keep brightness during calls has no hook on this board
	// and a receive or call never dims it)
	CHECK(dm32_bl_level(100, false) == 100u && dm32_bl_level(60, false) == 60u);

	if (failures == 0)
		printf("dm32BacklightTxTest: all passed\n");
	return failures != 0;
}
