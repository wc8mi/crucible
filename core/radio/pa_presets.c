// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "radio/pa_presets.h"

#if CONFIG_PA_LEVEL_GUIDE
#include "board.h"
#include "radio/radio.h"

bool pa_presets_valid(uint32_t hz, const uint16_t drive[SETTINGS_PA_LEVELS])
{
	uint16_t previous = 0, previous_base = 0;
	bool free = radio_pa_drive_free(hz, NULL);
	for (uint8_t l = 0; l < SETTINGS_PA_LEVELS; l++) {
		uint16_t step = drive[l];
		if (l >= board.power_count) {
			if (step != 0u)
				return false;
			continue;
		}
		uint16_t base = 0, min = 0, max = 0;
		bool ok = radio_pa_drive_bounds_for(hz, l, drive, &base, &min, &max);	// the table's own neighbors
		if (step != 0u && (!ok || step < min || step > max))
			return false;
		if (radio_pa_drive_alias(hz, l) != l) {
			if (step != 0u)
				return false;
			continue;
		}
		uint16_t effective = step != 0u ? step : base;
		// Order holds where the board's own drives have it: a table that dips is not the preset's to fix
		if (!free && l != 0u && base >= previous_base && effective < previous)
			return false;
		previous = effective;
		previous_base = base;
	}
	return true;
}

bool pa_presets_range(uint32_t hz, uint8_t level, const uint16_t drive[SETTINGS_PA_LEVELS], uint16_t *ref,
		      uint16_t *lo, uint16_t *hi)
{
	*ref = *lo = *hi = 0;
	// Against drive[], the values being edited, never the slot saved at hz: a neighbor staged past its saved value
	// moves the limit with it
	if (!radio_pa_drive_bounds_for(hz, level, drive, ref, lo, hi))
		return false;
	if (radio_pa_drive_free(hz, NULL))
		return true;	// no order between levels
	for (int i = (int)level - 1; i >= 0; i--) {
		uint16_t base = 0, min = 0, max = 0;
		if (radio_pa_drive_alias(hz, (uint8_t)i) != (uint8_t)i)
			continue;
		(void)radio_pa_drive_bounds_for(hz, (uint8_t)i, drive, &base, &min, &max);
		if (base == 0u)
			continue;
		uint16_t effective = drive[i] != 0u ? drive[i] : base;
		if (*ref >= base && effective > *lo)
			*lo = effective;
		break;
	}
	for (uint8_t n = (uint8_t)(level + 1u); n < board.power_count && n < SETTINGS_PA_LEVELS; n++) {
		uint16_t base = 0, min = 0, max = 0;
		if (radio_pa_drive_alias(hz, n) != n)
			continue;
		(void)radio_pa_drive_bounds_for(hz, n, drive, &base, &min, &max);
		if (base == 0u)
			continue;
		uint16_t effective = drive[n] != 0u ? drive[n] : base;
		if (base >= *ref && effective < *hi)
			*hi = effective;
		break;
	}
	return true;
}

uint16_t pa_presets_step_grid(uint16_t ref, uint16_t unit, uint16_t lo, uint16_t hi, uint16_t cur, int steps)
{
	if (steps == 0 || unit == 0u)
		return cur;
	int32_t u = unit, low = (lo + u - 1) / u, high = hi / u;
	// The value shown now. A stored value off the whole units (a file's) counts from the next whole unit the way the
	// key goes, so the first step lands there: 1017 goes up to 1024 and down to 1008 in units of 16
	int32_t at = cur == 0u ? (ref + u / 2) / u : steps > 0 ? cur / u : (cur + u - 1) / u;
	int32_t n = at + steps;
	n = n < low ? low : n > high ? high : n;
	if (low > high || (steps > 0 ? n <= at : n >= at))
		return cur;
	// The value that shows the reference is the reference itself, so the steps lead back to it, but only where the
	// reference lies the way the key goes: Down from 3025 goes to 3024, never up to a reference of 3027
	int32_t d = cur != 0u ? cur : ref;
	if (n == (ref + u / 2) / u && (steps > 0 ? ref > d : ref < d))
		return 0u;
	return (uint16_t)(n * u);
}

// The whole steps from ref to d, rounded down (up = false) or up
static int32_t pa_whole_steps(int32_t d, int32_t ref, int32_t unit, bool up)
{
	int32_t delta = d - ref, n = delta / unit;	// toward zero
	if (delta % unit != 0 && (delta > 0) == up)
		n += up ? 1 : -1;
	return n;
}

uint16_t pa_presets_step(uint16_t ref, uint16_t unit, uint16_t lo, uint16_t hi, uint16_t cur, int steps)
{
	if (steps == 0 || unit == 0u)
		return cur;
	bool up = steps > 0;
	int32_t d = cur != 0u ? cur : ref;
	// Off the grid (a value from a file), the first step goes to the next grid value that way
	int32_t n = pa_whole_steps(d, ref, unit, !up) + steps;
	int32_t value = (int32_t)ref + n * unit;
	if (up) {
		if (value > hi && n != 0)
			n = hi >= lo ? pa_whole_steps(hi, ref, unit, false) : 0;
		if (n != 0 && (int32_t)ref + n * unit < lo)
			n = pa_whole_steps(lo, ref, unit, true);
	} else {
		if (value < lo && n != 0)
			n = hi >= lo ? pa_whole_steps(lo, ref, unit, true) : 0;
		if (n != 0 && (int32_t)ref + n * unit > hi)
			n = pa_whole_steps(hi, ref, unit, false);
	}
	value = (int32_t)ref + n * unit;
	bool allowed = n == 0 || (value >= lo && value <= hi);
	bool moved = up ? value > d : value < d;
	if (!allowed || !moved) {
		// Past the last grid value: back to the reference when it lies that way
		if (up ? d < ref : d > ref)
			return 0u;
		return cur;
	}
	return n == 0 ? 0u : (uint16_t)value;
}
#endif
