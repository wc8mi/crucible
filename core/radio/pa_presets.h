// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The power level presets' rules, shared by the debug link's LEVEL_STORE and SLOT_STORE (debuglink.md 3.31) and the
// calibration menu (docs/spec/ui.md 2.8): what a slot may hold, how far a level may go beside the other levels, and the menu's
// steps. A drive of 0 is "no preset": the drive in force without the slot (the reference) applies
#ifndef RF_PA_PRESETS_H
#define RF_PA_PRESETS_H

#include <stdbool.h>
#include <stdint.h>
#include "settings/settings.h"

#if CONFIG_PA_LEVEL_GUIDE

// Each value within the board's bounds at hz, and no level under the one below it, unless the board leaves the levels
// to the user (radio_pa_drive_free). The neighbors are drive[]'s own, never the slot saved at hz
bool pa_presets_valid(uint32_t hz, const uint16_t drive[SETTINGS_PA_LEVELS]);

// level's limits at hz with the other levels at drive[]: its bounds, narrowed by its neighbors' adjusted values in
// drive[] (the values staged, not the slot saved at hz) unless the levels are the user's choice.
// *ref is the reference, which is always allowed (stored as 0) even outside lo..hi. False: the level can't be
// adjusted at all
bool pa_presets_range(uint32_t hz, uint8_t level, const uint16_t drive[SETTINGS_PA_LEVELS], uint16_t *ref,
		      uint16_t *lo, uint16_t *hi);

// The value steps steps of unit drive counts from cur (0 = the reference): ref + n * unit within lo..hi, or 0 at
// the reference. cur unchanged where there is no further step
uint16_t pa_presets_step(uint16_t ref, uint16_t unit, uint16_t lo, uint16_t hi, uint16_t cur, int steps);

// The same where the levels are the user's choice: the values are whole multiples of unit, so the number shown is the
// drive / unit. The number that shows ref gives 0
uint16_t pa_presets_step_grid(uint16_t ref, uint16_t unit, uint16_t lo, uint16_t hi, uint16_t cur, int steps);

#endif
#endif
