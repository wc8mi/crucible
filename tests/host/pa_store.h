// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A preset written by its frequency, for the tests: in the slot that has the frequency, whose drives must be expected,
// else in the first free one
#ifndef TEST_PA_STORE_H
#define TEST_PA_STORE_H
#include <string.h>
#include "settings/settings.h"

static bool test_pa_store(const settings_pa_profile_t *want, const uint16_t *expected, uint32_t now_ms)
{
	settings_pa_profile_t slots[SETTINGS_PA_PROFILES], prior = { 0 };
	if (!settings_pa_slots(slots))
		return false;
	unsigned at = 0;
	while (at < SETTINGS_PA_PROFILES && slots[at].hz != want->hz)
		at++;
	if (at < SETTINGS_PA_PROFILES) {
		prior.hz = want->hz;
		memcpy(prior.drive, expected, sizeof prior.drive);
	} else {
		for (at = 0; at < SETTINGS_PA_PROFILES && slots[at].hz != 0u; at++)
			;
	}
	return at < SETTINGS_PA_PROFILES && settings_pa_store_slot((uint8_t)at, want, &prior, now_ms);
}
#endif
