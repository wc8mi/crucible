// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV transmit power tuning (hal/hal_pa_tune.h, docs/spec/hardware-dm32.md 11.5): a person's own bytes for the
// factory calibration's three PA rows (low, mid, high) at each of its five points per band, laid over the factory rows
// by baofeng_cal.c (bf_cal_power_own) and stored in the power tuning sector (DM32_PA_SECTOR). The factory page is only
// read. The levels are those of power_levels.h on the rows in force: the lowest is a fixed drive (level_fixed), VHF's
// others are places on all three rows, UHF's others are parts of the high row alone, so UHF's low and mid rows change
// no level: set refuses a value there (row_used), and the editor shows them greyed.
//
// Checked twice. At set: each value from the band's min to its cap, none on a row no level uses, and with the factory
// bytes where none is set, the used rows rise at every point; else nothing is stored. At start-up: a stored band that
// no longer passes (a changed calibration, a lower cap in a newer firmware) is ignored, the factory rows apply, and
// patune.ignored says so. The cap is DM32_PA_TUNE_MAX_VHF / _UHF, or while that is 0 the highest byte of the band's
// high row, so a tuning never drives harder than the factory's top. The min is the 500 mW level's fixed drive at the
// band's top in row bytes: under it a row is below the lowest level everywhere on the band, and every level placed on
// it would only take that fixed drive. Pure: the flash comes in at load, so this runs in dm32PaTuneTest against a RAM
// flash and a calibration image.
#include <string.h>
#include "config.h"
#include "pa_tune_dm32.h"
#include "power_levels.h"

#if CONFIG_PA_TUNE

#include "storage/record_sector.h"

#define BANDS		2u
#define ROWS		BF_CAL_PA_ROWS
#define POINTS		BF_CAL_PA_POINTS
#define BAND_VALUES	(ROWS * POINTS)
#define VHF_TOP_HZ	174000000u	// the bands' tops (board.toml): the floor is lowest there
#define UHF_TOP_HZ	480000000u

// The radio's own per-band cap in row bytes, set from a wattmeter. 0: the band's highest high-row byte
#ifndef DM32_PA_TUNE_MAX_VHF
#define DM32_PA_TUNE_MAX_VHF	0u
#endif
#ifndef DM32_PA_TUNE_MAX_UHF
#define DM32_PA_TUNE_MAX_UHF	0u
#endif
static const uint8_t cap_own[BANDS] = { DM32_PA_TUNE_MAX_VHF, DM32_PA_TUNE_MAX_UHF };

static const record_sector_t pa_sector = {
	.addr = DM32_PA_SECTOR, .size = DM32_PA_SECTOR_SIZE, .magic = { 'D', '3', '2', 'P' },
	.record_size = 4u + DM32_PA_TUNE_BYTES + 4u,
};

static uint32_t vhf_hz[POINTS], uhf_hz[POINTS];
// The range is set at load: the min from the floor, the cap from the calibration when the radio has none of its own.
// first_min 0: no rule of its own for the first row. The 500 mW level is a fixed drive, but the levels over it never
// go under that floor (dm32_level_drive), so no first row leaves a level dark and set refuses none for it
static pa_tune_band_t bands[BANDS] = {
	[BF_CAL_VHF] = { .name = "VHF", .points = POINTS, .point_hz = vhf_hz, .first_min = 0 },
	[BF_CAL_UHF] = { .name = "UHF", .points = POINTS, .point_hz = uhf_hz, .first_min = 0 },
};
// The factory's names for its rows (hardware-dm32.md 11.2), lowest drive first
static const char *const row_names[ROWS] = { "Low", "Mid", "High" };

static const hal_flash_t *store;	// NULL: nothing can be stored
static uint8_t stored[DM32_PA_TUNE_BYTES];	// as in the record; 0 = the factory's
static uint8_t live[BANDS][BAND_VALUES];	// what baofeng_cal.c lays over the factory rows while the band passes
static bool ignored_band[BANDS];

// UHF levels 1-4 are parts of the high row (dm32_level_drive): its low and mid rows reach no level
static bool row_used(uint8_t band, uint8_t row)
{
	return band != BF_CAL_UHF || row == ROWS - 1u;
}

// The highest byte the high row has on the band, or the radio's own cap; 0 without calibration
static uint8_t cap(uint8_t band)
{
	uint8_t top = 0, v;
	for (uint8_t i = 0; i < POINTS; i++) {
		if (bf_cal_power_factory(band, ROWS - 1u, i, &v) && v > top) {
			top = v;
		}
	}
	return cap_own[band] != 0u && top != 0u ? cap_own[band] : top;
}

// A band's own rows (0 = the factory's) in range, none on an unused row, and the used rows rising over the factory's
static pa_tune_result_t check(uint8_t band, const uint8_t *t)
{
	for (uint8_t i = 0; i < POINTS; i++) {
		uint8_t prev = 0;
		bool first = true;
		for (uint8_t r = 0; r < ROWS; r++) {
			uint8_t v = t[r * POINTS + i], f;
			if (v != 0u && (!row_used(band, r) || v < bands[band].min || v > bands[band].max)) {
				return PA_TUNE_RANGE;
			}
			if (!bf_cal_power_factory(band, r, i, &f)) {
				return PA_TUNE_RANGE;	// no calibration: nothing to tune
			}
			if (!row_used(band, r)) {
				continue;
			}
			v = v != 0u ? v : f;
			if (!first && v <= prev) {
				return PA_TUNE_ORDER;
			}
			prev = v;
			first = false;
		}
	}
	return PA_TUNE_OK;
}

// The stored bytes into the rows baofeng_cal.c lays over the factory's, each band checked as at set
static void apply(void)
{
	for (uint8_t b = 0; b < BANDS; b++) {
		const uint8_t *t = &stored[b * BAND_VALUES];
		bool any = false;
		for (uint8_t i = 0; i < BAND_VALUES; i++) {
			any |= t[i] != 0u;
		}
		bool bad = any && check(b, t) != PA_TUNE_OK;
		// The radio task reads the rows at each key-up; the debug link only writes them while the radio receives
		bf_cal_power_own(b, NULL);
		memcpy(live[b], t, sizeof live[b]);
		ignored_band[b] = bad;
		bf_cal_power_own(b, any && !bad ? live[b] : NULL);
	}
}

void dm32_pa_tune_load(const hal_flash_t *flash)
{
	store = flash != NULL && flash->size != 0u && flash->erase_size == DM32_PA_SECTOR_SIZE ? flash : NULL;
	for (uint8_t i = 0; i < POINTS; i++) {
		vhf_hz[i] = bf_cal_power_point_hz(BF_CAL_VHF, i);
		uhf_hz[i] = bf_cal_power_point_hz(BF_CAL_UHF, i);
	}
	bands[BF_CAL_VHF].min = (uint16_t)((dm32_floor_drive(VHF_TOP_HZ) + 15u) / 16u);
	bands[BF_CAL_UHF].min = (uint16_t)((dm32_floor_drive(UHF_TOP_HZ) + 15u) / 16u);
	for (uint8_t b = 0; b < BANDS; b++) {
		bands[b].max = cap(b);
	}
	if (store == NULL || !record_sector_load(store, &pa_sector, stored)) {
		memset(stored, 0, sizeof stored);
	}
	apply();
}

static uint16_t factory(uint8_t band, uint8_t row, uint8_t point)
{
	uint8_t v;
	return bf_cal_power_factory(band, row, point, &v) ? v : PA_TUNE_NONE;
}

static uint16_t own(uint8_t band, uint8_t row, uint8_t point)
{
	if (band >= BANDS || row >= ROWS || point >= POINTS) {
		return PA_TUNE_NONE;
	}
	uint8_t v = stored[band * BAND_VALUES + row * POINTS + point];
	return v != 0u ? v : PA_TUNE_NONE;
}

static bool save(const uint8_t next[DM32_PA_TUNE_BYTES])
{
	if (store == NULL || !record_sector_save(store, &pa_sector, next)) {
		return false;
	}
	memcpy(stored, next, sizeof stored);
	apply();
	return true;
}

static pa_tune_result_t set(uint8_t band, const uint16_t *values)
{
	uint8_t t[BAND_VALUES] = { 0 };
	if (band >= BANDS) {
		return PA_TUNE_RANGE;
	}
	for (uint8_t i = 0; i < BAND_VALUES; i++) {
		uint16_t v = values[i];
		if (v == PA_TUNE_NONE) {
			continue;
		}
		if (v < bands[band].min || v > bands[band].max) {
			return PA_TUNE_RANGE;
		}
		t[i] = (uint8_t)v;
	}
	pa_tune_result_t res = check(band, t);
	if (res != PA_TUNE_OK) {
		return res;
	}
	uint8_t next[DM32_PA_TUNE_BYTES];
	memcpy(next, stored, sizeof next);
	memcpy(&next[band * BAND_VALUES], t, sizeof t);
	return save(next) ? PA_TUNE_OK : PA_TUNE_STORE;
}

static bool clear(void)
{
	static const uint8_t none[DM32_PA_TUNE_BYTES];
	return save(none);
}

static uint16_t level_drive(uint8_t band, uint8_t point, uint8_t level)
{
	if (band >= BANDS || point >= POINTS || level >= DM32_POWER_LEVELS) {
		return PA_TUNE_NONE;
	}
	return dm32_level_drive_at(bands[band].point_hz[point], level);
}

static bool ignored(uint8_t band)
{
	return band < BANDS && ignored_band[band];
}

// The 500 mW level is a fixed drive over the PA's turn-on (dm32_floor_drive), not made from the rows
static bool level_fixed(uint8_t level)
{
	return level == 0u;
}

const hal_pa_tune_t dm32_pa_tune = {
	.rows = ROWS,
	.row_names = row_names,
	.band_count = BANDS,
	.bands = bands,
	.levels = DM32_POWER_LEVELS,	// board.c power_names
	.unit = "drive step",
	.factory = factory,
	.own = own,
	.set = set,
	.clear = clear,
	.level_drive = level_drive,
	.ignored = ignored,
	.level_fixed = level_fixed,
	.row_used = row_used,
};

#else

void dm32_pa_tune_load(const hal_flash_t *flash)
{
	(void)flash;
}

#endif
