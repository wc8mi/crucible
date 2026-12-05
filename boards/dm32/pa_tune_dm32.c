// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV transmit power tuning (hal/hal_pa_tune.h, docs/spec/hardware-dm32.md 11.5): a person's own bytes for the
// factory calibration's three PA rows (low, mid, high) at each of its five points per band, laid over the factory rows
// by baofeng_cal.c (bf_cal_power_own) and stored in the power tuning sector (DM32_PA_SECTOR). The factory page is only
// read: nothing here writes outside that sector. The levels are those of power_levels.h on the rows in force: VHF's
// are places on all three rows, UHF's parts of the high row alone, so UHF's low and mid rows change no level: set
// refuses a value there (row_used), and the editor shows them greyed. The lowest, 500 mW, is extended down from 1 W
// and 2.5 W (dm32_floor_drive), so a tuning moves it too: at every point it must stay at or over DM32_TUNE_FLOOR_DAC,
// or over the factory rows' own 500 mW where that is lower, so no tuning can put it under the PA's turn-on.
//
// Checked twice. At set: each value from the band's min to its cap, none on a row no level uses, and with the factory
// bytes where none is set, the used rows rise at every point and 500 mW stays over its floor; else nothing is stored.
// At start-up: a stored band that no longer passes (a changed calibration, a lower cap or a higher floor in a newer
// firmware) is ignored, the factory rows apply, and patune.ignored says so. The cap is DM32_PA_TUNE_MAX_VHF / _UHF,
// or while that is 0 the highest byte of the band's high row, so a tuning never drives harder than the factory's top.
// The min is DM32_TUNE_FLOOR_DAC in row bytes: 500 mW is under the first row's drive (VHF) or a part of the high row
// (UHF), so a row under it leaves 500 mW under the floor. Pure: the flash comes in at load, so this runs in
// dm32PaTuneTest against a RAM flash and a calibration image.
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

// The radio's own per-band cap in row bytes, set from a wattmeter. 0: the band's highest high-row byte
#ifndef DM32_PA_TUNE_MAX_VHF
#define DM32_PA_TUNE_MAX_VHF	0u
#endif
#ifndef DM32_PA_TUNE_MAX_UHF
#define DM32_PA_TUNE_MAX_UHF	0u
#endif
static const uint8_t cap_own[BANDS] = { DM32_PA_TUNE_MAX_VHF, DM32_PA_TUNE_MAX_UHF };

// The least drive a tuning may give the 500 mW level at a calibration point: the highest PA drop-out swept on the
// measured radio (934, hardware-dm32.md 11.4) and the 60 counts of margin the factory rows' 500 mW keeps over it. A
// radio whose factory rows give less there keeps its factory value as the floor: a tuning may not lower it further
#define DM32_TUNE_FLOOR_DAC	994u

static const record_sector_t pa_sector = {
	.addr = DM32_PA_SECTOR, .size = DM32_PA_SECTOR_SIZE, .magic = { 'D', '3', '2', 'P' },
	.record_size = 4u + DM32_PA_TUNE_BYTES + 4u,
};

static uint32_t vhf_hz[POINTS], uhf_hz[POINTS];
// The range is set at load: the cap from the calibration when the radio has none of its own. first_min 0: no rule of
// its own for the first row; the 500 mW floor check covers the rows the lowest level is made from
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

// The 500 mW level's drive at a band's point on rows of bytes (x 16 = DAC)
static uint16_t floor_at(uint8_t band, uint8_t point, const uint8_t v[ROWS])
{
	const bf_cal_power_points_t rows = { .low = (uint16_t)(v[0] * 16u), .mid = (uint16_t)(v[1] * 16u),
		.high = (uint16_t)(v[2] * 16u) };
	return dm32_floor_drive(&rows, bands[band].point_hz[point]);
}

// A band's own rows (0 = the factory's) in range, none on an unused row, the used rows rising over the factory's, and
// the 500 mW level at every point at or over DM32_TUNE_FLOOR_DAC or the factory rows' own 500 mW, the lower
static pa_tune_result_t check(uint8_t band, const uint8_t *t)
{
	for (uint8_t i = 0; i < POINTS; i++) {
		uint8_t prev = 0, fac[ROWS], use[ROWS];
		bool first = true;
		for (uint8_t r = 0; r < ROWS; r++) {
			uint8_t v = t[r * POINTS + i], f;
			if (v != 0u && (!row_used(band, r) || v < bands[band].min || v > bands[band].max)) {
				return PA_TUNE_RANGE;
			}
			if (!bf_cal_power_factory(band, r, i, &f)) {
				return PA_TUNE_RANGE;	// no calibration: nothing to tune
			}
			fac[r] = f;
			use[r] = v != 0u ? v : f;
			if (!row_used(band, r)) {
				continue;
			}
			v = use[r];
			if (!first && v <= prev) {
				return PA_TUNE_ORDER;
			}
			prev = v;
			first = false;
		}
		uint16_t least = floor_at(band, i, fac);
		least = least < DM32_TUNE_FLOOR_DAC ? least : DM32_TUNE_FLOOR_DAC;
		if (floor_at(band, i, use) < least) {
			return PA_TUNE_RANGE;	// 500 mW would sit under the PA's turn-on: it drops out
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
	for (uint8_t b = 0; b < BANDS; b++) {
		bands[b].min = (DM32_TUNE_FLOOR_DAC + 15u) / 16u;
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
	.row_used = row_used,
};

#else

void dm32_pa_tune_load(const hal_flash_t *flash)
{
	(void)flash;
}

#endif
