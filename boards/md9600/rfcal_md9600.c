// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// MD-9600 calibration as the RF code uses it (md9600.h; docs/spec/hardware-md9600.md 11, 19.8): the PA drive per power
// level and the squelch thresholds, on top of the row reader (cal_md9600.h). The layout is unverified, so a row group
// counts only when it looks plausible: PA drive present at every point and rising with the level, squelch thresholds
// present and level 1 apart from level 9. Anything else refuses transmit or leaves the noise reading unscaled.
#include "md9600.h"

// The factory PA rows, lowest first
static const md9600_cal_row_t pa_row[MD9600_FACTORY_PA_ROWS] = {
	MD9600_CAL_POWER_LOW, MD9600_CAL_POWER_MID_LOW, MD9600_CAL_POWER_MID, MD9600_CAL_POWER_HIGH,
};

// The power levels follow the factory rows' labels (hardware-md9600.md 5.6, 11.2): 5 W is the 5 W row, 10 W the 10 W
// row, 25 W the 25 W row, the top a fixed step over the 40 W row. On one radio the rows put out about their labels; on
// another the low rows gave about twice theirs, so a radio like that one reads high, the safe side. The lowest level
// is a fixed drive at least 20 counts over the drive where the power loop loses control (the PA jumps to about 10 W
// there): nothing is calibrated that low, and the margin matters more. 1 W lies at a share of the span from the band's
// zero point up to the 5 W row; the share is interim, from one radio's on-air readings
typedef struct {
	uint16_t low;				// the lowest level: 100 mW (UHF) or 250 mW (VHF)
	uint16_t share_1w_pm;			// 1 W: per mille of the span from floor to row 0
	uint16_t top_step;			// the top level over the top row
	uint16_t floor;				// the drive where the output reaches zero
} pa_band_t;

static const pa_band_t pa_band[2] = {
	[MD9600_UHF] = { 456, 600, 337, 440 },
	[MD9600_VHF] = { 880, 440, 45, 870 },
};

// The levels' places in md9600_cal_apc's table
enum { LV_LOW, LV_1W, LV_5W, LV_10W, LV_25W, LV_TOP };	// 5 W to 25 W: rows 0-2

// The least drive between 1 W and the lowest level when a radio's low end is crowded (a row 0 close over the zero
// point): 1 W then degrades to a small step instead of refusing transmit
#define LOW_STEP_MIN	4u

// The calibration points of a band: UHF 9 from 400 MHz in 10 MHz steps, VHF 5 from 136 MHz in 9.5 MHz steps
static uint32_t point_hz(uint8_t band, uint8_t i)
{
	return band == MD9600_VHF ? 136000000u + i * 9500000u : 400000000u + i * 10000000u;
}

static uint8_t points(uint8_t band)
{
	return band == MD9600_VHF ? 5u : 9u;
}

// A PA row's byte at point i: a person's own value where own has one (power tuning, pa_tune_md9600.c; 0 = none),
// else the factory's. own: MD9600_FACTORY_PA_ROWS x MD9600_PA_POINTS_MAX, or NULL for the factory rows alone. An own
// value only stands in for a factory one: a radio without its factory rows transmits on none, own values or not
static bool pa_point(uint8_t band, const uint8_t *own, uint8_t row, uint8_t i, int32_t *v)
{
	uint8_t b;
	if (!md9600_cal_row_point(pa_row[row], band == MD9600_VHF, i, &b)) {
		return false;
	}
	*v = own != NULL && own[row * MD9600_PA_POINTS_MAX + i] != 0u ? own[row * MD9600_PA_POINTS_MAX + i] : b;
	return true;
}

static bool pa_ok(uint8_t band, const uint8_t *own)
{
	for (uint8_t i = 0; i < points(band); i++) {
		int32_t prev = 0;
		for (uint8_t l = 0; l < MD9600_FACTORY_PA_ROWS; l++) {
			int32_t v;
			if (!pa_point(band, own, l, i, &v) || v <= prev) {
				return false;
			}
			prev = v;
		}
	}
	return true;
}

static bool sql_ok(uint8_t band)
{
	for (uint8_t i = 0; i < points(band); i++) {
		int32_t l1, l9;
		if (!md9600_cal_row(MD9600_CAL_SQ1_OPEN, point_hz(band, i), &l1) ||
		    !md9600_cal_row(MD9600_CAL_SQ9_OPEN, point_hz(band, i), &l9) || l1 == l9) {
			return false;
		}
	}
	return true;
}

uint8_t md9600_cal_rf_rows(uint8_t band)
{
	int32_t v;
	uint8_t r = 0;
	if (md9600_cal_row(MD9600_CAL_RX_TUNE, point_hz(band, 0), &v)) {
		r |= MD9600_CALOK_RX;
	}
	if (pa_ok(band, md9600_pa_tune_own(band))) {
		r |= MD9600_CALOK_PA;
	}
	if (sql_ok(band)) {
		r |= MD9600_CALOK_SQL;
	}
	return r;
}

static uint8_t band_of_hz(uint32_t hz)
{
	return hz < MD9600_BAND_SPLIT_HZ ? MD9600_VHF : MD9600_UHF;
}

static uint16_t x16(int32_t v)
{
	v *= 16;	// DAC values and 12-bit readings are the stored byte x 16
	return (uint16_t)(v < 0 ? 0 : v > 4095 ? 4095 : v);
}

// A PA row at hz from its points (own values in place of the factory's where own has them), on the factory curve
static bool pa_row_at(uint32_t hz, const uint8_t *own, uint8_t row, uint16_t *dac)
{
	uint8_t band = band_of_hz(hz);
	int32_t v[9];
	if (row >= MD9600_FACTORY_PA_ROWS || !pa_ok(band, own)) {
		return false;
	}
	for (uint8_t i = 0; i < points(band); i++) {
		(void)pa_point(band, own, row, i, &v[i]);	// pa_ok read every point
	}
	*dac = x16(md9600_cal_curve(band == MD9600_VHF, v, hz));
	return *dac != 0;
}

bool md9600_cal_pa_row(uint32_t hz, uint8_t row, uint16_t *dac)
{
	return pa_row_at(hz, md9600_pa_tune_own(band_of_hz(hz)), row, dac);
}

static bool apc(uint32_t hz, const uint8_t *own, uint8_t power, uint16_t *dac)
{
	uint8_t band = band_of_hz(hz);
	const pa_band_t *b = &pa_band[band];
	uint16_t row[MD9600_FACTORY_PA_ROWS], lv[MD9600_POWER_LEVELS];
	if (power >= MD9600_POWER_LEVELS) {
		return false;
	}
	for (uint8_t r = 0; r < MD9600_FACTORY_PA_ROWS; r++) {
		if (!pa_row_at(hz, own, r, &row[r])) {
			return false;
		}
	}
	lv[LV_LOW] = b->low;
	// A row 0 close over the zero point crowds the low end: 1 W then sits at least LOW_STEP_MIN over the lowest level,
	// which the rising check below accepts while it stays under row 0
	uint32_t lo_span = row[0] > b->floor ? (uint32_t)(row[0] - b->floor) : 0u;
	uint32_t d = b->floor + (lo_span * b->share_1w_pm + 500u) / 1000u, min = (uint32_t)b->low + LOW_STEP_MIN;
	lv[LV_1W] = (uint16_t)(d < min ? min : d);
	for (uint8_t r = 0; r < 3u; r++) {
		lv[LV_5W + r] = row[r];
	}
	// The top level follows the radio's own top row (the rows differ between radios), up to the most drive we give the
	// PA: the output is flat well before it (2250 gave 47.1 W), so a row past it gets the most and still transmits
	uint32_t top = (uint32_t)row[MD9600_FACTORY_PA_ROWS - 1u] + b->top_step;
	lv[LV_TOP] = (uint16_t)(top > MD9600_APC_MAX ? MD9600_APC_MAX : top);
	// A radio whose rows don't fit transmits on no level rather than on a wrong one: rows not rising over the lowest
	// level, or no room under row 0 for 1 W's small step
	for (uint8_t l = 1; l < MD9600_POWER_LEVELS; l++) {
		if (lv[l] <= lv[l - 1u]) {
			return false;
		}
	}
	*dac = lv[power];
	return true;
}

bool md9600_cal_apc(uint32_t hz, uint8_t power, uint16_t *dac)
{
	return apc(hz, md9600_pa_tune_own(band_of_hz(hz)), power, dac);
}

void md9600_cal_pa_range(uint8_t band, uint8_t *min, uint8_t *max)
{
	// From one step over the band's zero point (no row may sit where the PA gives nothing) to the most drive a level
	// gets. md9600_cal_pa_check then asks for every level to transmit, which a low row 0 can still fail
	*min = band < 2u ? (uint8_t)(pa_band[band].floor / 16u + 1u) : 0xFFu;
	*max = (uint8_t)(MD9600_APC_MAX / 16u);
}

bool md9600_cal_pa_check(uint8_t band, const uint8_t *own)
{
	uint8_t min, max;
	if (band >= 2u) {
		return false;
	}
	md9600_cal_pa_range(band, &min, &max);
	for (uint8_t r = 0; r < MD9600_FACTORY_PA_ROWS; r++) {
		for (uint8_t i = 0; i < points(band); i++) {
			uint8_t v = own[r * MD9600_PA_POINTS_MAX + i];
			if (v != 0u && (v < min || v > max)) {
				return false;
			}
		}
	}
	// Every level transmits at every point with these rows: the rows rise, and the levels they give rise too
	for (uint8_t i = 0; i < points(band); i++) {
		for (uint8_t l = 0; l < MD9600_POWER_LEVELS; l++) {
			uint16_t d;
			if (!apc(point_hz(band, i), own, l, &d)) {
				return false;
			}
		}
	}
	return true;
}

bool md9600_cal_pa_factory(uint8_t band, uint8_t row, uint8_t point, uint8_t *v)
{
	int32_t x;
	if (band >= 2u || row >= MD9600_FACTORY_PA_ROWS || point >= points(band) || !pa_point(band, NULL, row, point, &x)) {
		return false;
	}
	*v = (uint8_t)x;
	return true;
}

uint16_t md9600_cal_apc_level(uint8_t band, uint8_t point, uint8_t power)
{
	uint16_t d;
	if (band >= 2u || point >= points(band) || !md9600_cal_apc(point_hz(band, point), power, &d)) {
		return 0xFFFFu;
	}
	return d;
}

uint16_t md9600_cal_apc_floor(uint8_t band)
{
	return band < 2u ? pa_band[band].floor : 0u;
}

bool md9600_cal_squelch(uint32_t hz, uint16_t *l1_open, uint16_t *l9_open)
{
	int32_t l1, l9;
	if (!sql_ok(band_of_hz(hz)) || !md9600_cal_row(MD9600_CAL_SQ1_OPEN, hz, &l1) ||
	    !md9600_cal_row(MD9600_CAL_SQ9_OPEN, hz, &l9)) {
		return false;
	}
	*l1_open = x16(l1);	// the thresholds are 8-bit readings: the 12-bit average >> 4 (unverified)
	*l9_open = x16(l9);
	return *l1_open != *l9_open;
}
