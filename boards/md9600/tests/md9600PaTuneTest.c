// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 transmit power tuning (pa_tune_md9600.c) on the real calibration reader and PA levels (cal_md9600.c,
// rfcal_md9600.c) with a synthetic factory table and a fake record store: own values in place of the factory's, the
// refusals at set (range, rows that don't rise, a store that fails), back to factory, a stored table that fails the
// check at start-up ignored, and the factory table never written. Built again with CONFIG_PA_TUNE=0
// (md9600PaTuneTestOff): the factory rows alone, whatever is stored.
#include <stdio.h>
#include <string.h>
#include "md9600.h"
#include "store_md9600.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// The factory table in the security registers: read only, as on the radio
static uint8_t sec[3][256];

bool md9600_flash_read_security(uint8_t reg, uint32_t offset, void *buf, uint32_t len)
{
	if (reg < 1 || reg > 3 || offset + len > 256) {
		return false;
	}
	memcpy(buf, sec[reg - 1] + offset, len);
	return true;
}

// The record store (store_md9600.c is tested on the flash model in md9600StoreTest)
static uint8_t rec[MD9600_PA_TUNE_BYTES];
static bool rec_found, store_fails;
static int stores;

bool md9600_flash_pa_load(uint8_t own[56])
{
	memcpy(own, rec, sizeof rec);
	return rec_found;
}

bool md9600_flash_pa_store(const uint8_t own[56])
{
	if (store_fails) {
		return false;
	}
	stores++;
	memcpy(rec, own, sizeof rec);
	rec_found = true;
	return true;
}

static const uint16_t pa_off_u[4] = { 0x20, 0x1A0, 0x190, 0x10 }, pa_off_v[4] = { 0x29, 0x1A9, 0x199, 0x19 };
// Dave's radio's factory rows near 443.6 MHz (2026-12-02: 1040/1104/1264/1904 DAC), the same at every UHF point here;
// VHF from the RF sequencing test's radio
static const uint8_t fac_u[4] = { 65, 69, 79, 119 }, fac_v[4] = { 62, 67, 71, 110 };

static void factory_fill(void)
{
	memset(sec, 0xFF, sizeof sec);
	memset(&sec[0][0x30], 100, 9);	// the front-end tuning rows (UHF 0x30, VHF 0x39): a level needs its band's
	memset(&sec[0][0x39], 50, 5);
	for (uint8_t r = 0; r < 4; r++) {
		for (uint8_t i = 0; i < 9; i++) {
			sec[(pa_off_u[r] + i) / 256][(pa_off_u[r] + i) % 256] = (uint8_t)(fac_u[r] + i);	// rising with frequency
		}
		for (uint8_t i = 0; i < 5; i++) {
			sec[(pa_off_v[r] + i) / 256][(pa_off_v[r] + i) % 256] = fac_v[r];
		}
	}
	md9600_cal_load();
}

static uint32_t uhf_hz(uint8_t i)
{
	return 400000000u + i * 10000000u;
}

static uint16_t apc(uint32_t hz, uint8_t level)
{
	uint16_t d = 0;
	return md9600_cal_apc(hz, level, &d) ? d : 0xFFFFu;
}

#if CONFIG_PA_TUNE
static const hal_pa_tune_t *pt = &md9600_pa_tune;

// A band's table for set(): every value PA_TUNE_NONE (the factory's)
static void none(uint16_t *v, uint8_t band)
{
	for (uint32_t i = 0; i < 4u * pt->bands[band].points; i++) {
		v[i] = PA_TUNE_NONE;
	}
}

static void test_description(void)
{
	for (uint8_t b = 0; b < 2; b++) {
		uint8_t min, max;
		md9600_cal_pa_range(b, &min, &max);
		CHECK(pt->bands[b].min == min && pt->bands[b].max == max);
		CHECK(pt->bands[b].points == (b == MD9600_UHF ? 9 : 5));
	}
	CHECK(pt->bands[MD9600_UHF].min == 28 && pt->bands[MD9600_VHF].min == 55 && pt->bands[0].max == 218);
	CHECK(pt->bands[MD9600_UHF].first_min == 29 && pt->bands[MD9600_VHF].first_min == 56);
	CHECK(pt->bands[MD9600_UHF].point_hz[4] == 440000000u && pt->bands[MD9600_VHF].point_hz[1] == 145500000u);
	CHECK(pt->rows == 4 && pt->levels == MD9600_POWER_LEVELS && strcmp(pt->row_names[3], "H+ (40 W)") == 0);
}

static void test_factory_view(void)
{
	memset(rec, 0, sizeof rec);
	rec_found = false;
	factory_fill();
	md9600_pa_tune_load();
	CHECK(md9600_pa_tune_own(MD9600_UHF) == NULL && md9600_pa_tune_own(MD9600_VHF) == NULL);
	CHECK(pt->factory(MD9600_UHF, 0, 0) == 65 && pt->factory(MD9600_UHF, 3, 8) == 127);
	CHECK(pt->factory(MD9600_VHF, 2, 4) == 71);
	CHECK(pt->own(MD9600_UHF, 0, 0) == PA_TUNE_NONE && pt->own(MD9600_VHF, 3, 4) == PA_TUNE_NONE);
	CHECK(pt->own(MD9600_VHF, 0, 5) == PA_TUNE_NONE && pt->own(2, 0, 0) == PA_TUNE_NONE);
	for (uint8_t l = 0; l < MD9600_POWER_LEVELS; l++) {
		CHECK(pt->level_drive(MD9600_UHF, 4, l) == apc(uhf_hz(4), l));
	}
	CHECK(pt->level_drive(MD9600_UHF, 4, 1) == (65 + 4) * 16);	// L is the 5 W row
	CHECK(!pt->ignored(MD9600_UHF) && !pt->ignored(MD9600_VHF));
}

// first_min is the lowest row 0 the radio's own check takes (L must drive over -L): it passes at every point, one
// under it fails, and it is in the range, so the editor names the cell the check refuses (u120)
static void test_first_min(void)
{
	factory_fill();
	for (uint8_t b = 0; b < 2; b++) {
		uint8_t own[MD9600_FACTORY_PA_ROWS * MD9600_PA_POINTS_MAX] = { 0 };
		uint16_t fm = pt->bands[b].first_min;
		CHECK(fm > pt->bands[b].min && fm <= pt->bands[b].max);
		for (uint8_t i = 0; i < pt->bands[b].points; i++) {
			own[i] = (uint8_t)fm;
		}
		CHECK(md9600_cal_pa_check(b, own));
		own[0] = (uint8_t)(fm - 1u);
		CHECK(!md9600_cal_pa_check(b, own));
	}
}

static void test_set(void)
{
	uint16_t v[36];
	uint8_t sec_before[sizeof sec];
	memcpy(sec_before, sec, sizeof sec);
	uint16_t top_other = apc(uhf_hz(3), 4), five_w = apc(uhf_hz(4), 1);

	// One own value: the 40 W row at 440 MHz, 130 in place of 123
	none(v, MD9600_UHF);
	v[3 * 9 + 4] = 130;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_OK && stores == 1);
	CHECK(rec[3 * 9 + 4] == 130 && rec[3 * 9 + 3] == 0 && rec[0] == 0);
	CHECK(md9600_pa_tune_own(MD9600_UHF) != NULL && md9600_pa_tune_own(MD9600_VHF) == NULL);
	CHECK(pt->own(MD9600_UHF, 3, 4) == 130 && pt->own(MD9600_UHF, 3, 3) == PA_TUNE_NONE);
	CHECK(pt->factory(MD9600_UHF, 3, 4) == 123);	// the factory value still shows
	CHECK(apc(uhf_hz(4), 4) == 130 * 16 + 337 && pt->level_drive(MD9600_UHF, 4, 4) == 130 * 16 + 337);
	CHECK(apc(uhf_hz(3), 4) == top_other && apc(uhf_hz(4), 1) == five_w);	// other points and rows: factory
	uint16_t row;
	CHECK(md9600_cal_pa_row(445000000u, 3, &row) && row == (130 + 124) / 2 * 16);	// halfway to the factory 124 at 450 MHz

	// A whole row scaled: the 5 W row at every UHF point down 10 %
	none(v, MD9600_UHF);
	for (uint8_t i = 0; i < 9; i++) {
		v[i] = (uint16_t)((65 + i) * 9 / 10);
	}
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_OK && stores == 2);
	CHECK(rec[3 * 9 + 4] == 0);	// the table is the whole band: the 40 W value is gone
	CHECK(apc(uhf_hz(0), 1) == 58 * 16 && apc(uhf_hz(4), 4) == 123 * 16 + 337);

	// Refused: nothing stored, nothing changed
	int s = stores;
	uint16_t before = apc(uhf_hz(0), 1);
	none(v, MD9600_UHF);
	v[0] = 27;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_RANGE);
	v[0] = 219;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_RANGE);
	v[0] = 0x1FF;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_RANGE);
	v[0] = 70;	// the 5 W row over the 10 W row (69)
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_ORDER);
	v[0] = 28;	// in range, but under -L (456)
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_ORDER);
	none(v, MD9600_VHF);
	v[0] = 54;
	CHECK(pt->set(MD9600_VHF, v) == PA_TUNE_RANGE);
	v[0] = 55;	// VHF: 55 x 16 is -L's drive (880); L must sit over it, from 56 on
	CHECK(pt->set(MD9600_VHF, v) == PA_TUNE_ORDER);
	none(v, MD9600_UHF);
	v[9 + 4] = 200;	// the 10 W row at 440 MHz over the 25 W and 40 W rows there
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_ORDER);
	store_fails = true;
	none(v, MD9600_UHF);
	v[0] = 60;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_STORE);
	store_fails = false;
	CHECK(stores == s && apc(uhf_hz(0), 1) == before);

	// VHF beside UHF: both kept in the record
	none(v, MD9600_VHF);
	v[3 * 5 + 2] = 100;	// the 40 W row at 155 MHz down from 110
	CHECK(pt->set(MD9600_VHF, v) == PA_TUNE_OK);
	CHECK(rec[36 + 3 * 5 + 2] == 100 && rec[0] == 58);
	CHECK(apc(155000000u, 4) == 100 * 16 + 45 && md9600_pa_tune_own(MD9600_UHF) != NULL);

	// Back to factory: everything
	CHECK(pt->clear() && md9600_pa_tune_own(MD9600_UHF) == NULL && md9600_pa_tune_own(MD9600_VHF) == NULL);
	for (uint32_t i = 0; i < sizeof rec; i++) {
		CHECK(rec[i] == 0);
	}
	CHECK(apc(uhf_hz(4), 4) == 123 * 16 + 337 && apc(155000000u, 4) == 110 * 16 + 45);
	store_fails = true;
	CHECK(!pt->clear());
	store_fails = false;

	// The factory table was only ever read
	CHECK(memcmp(sec_before, sec, sizeof sec) == 0);
}

static void test_load(void)
{
	// A good stored table applies at start-up
	memset(rec, 0, sizeof rec);
	rec[3 * 9 + 0] = 120;
	rec[36] = 60;
	rec_found = true;
	md9600_pa_tune_load();
	CHECK(md9600_pa_tune_own(MD9600_UHF) != NULL && md9600_pa_tune_own(MD9600_VHF) != NULL);
	CHECK(apc(uhf_hz(0), 4) == 120 * 16 + 337 && apc(136000000u, 1) == 60 * 16);

	// A band that fails the check at use is ignored, alone: the factory rows apply there
	rec[36] = 75;	// the VHF 5 W row over its 10 W row (67)
	md9600_pa_tune_load();
	CHECK(pt->ignored(MD9600_VHF) && !pt->ignored(MD9600_UHF));
	CHECK(md9600_pa_tune_own(MD9600_VHF) == NULL && apc(136000000u, 1) == 62 * 16);
	CHECK(pt->own(MD9600_VHF, 0, 0) == 75);	// still shown as stored, so the editor can say why
	CHECK(apc(uhf_hz(0), 4) == 120 * 16 + 337);
	rec[3 * 9 + 0] = 250;	// out of range: UHF too
	md9600_pa_tune_load();
	CHECK(pt->ignored(MD9600_UHF) && apc(uhf_hz(0), 4) == 119 * 16 + 337);

	// No calibration: nothing to tune against, and nothing transmits
	memset(sec, 0xFF, sizeof sec);
	md9600_cal_load();
	memset(rec, 0, sizeof rec);
	md9600_pa_tune_load();
	CHECK(pt->factory(MD9600_UHF, 0, 0) == PA_TUNE_NONE && pt->level_drive(MD9600_UHF, 0, 2) == PA_TUNE_NONE);
	uint16_t v[36];
	none(v, MD9600_UHF);
	v[0] = 60;
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_ORDER);
	// A full own table still needs the calibration: nothing transmits without the factory block (19.8)
	for (uint8_t r = 0; r < 4; r++) {
		for (uint8_t i = 0; i < 9; i++) {
			v[r * 9 + i] = fac_u[r];
		}
	}
	CHECK(pt->set(MD9600_UHF, v) == PA_TUNE_ORDER);
	factory_fill();
	pt->clear();
}
#else
static void test_off(void)
{
	// A tuning stored by a build with the switch on stays unused
	memset(rec, 0, sizeof rec);
	rec[0] = 60;
	rec_found = true;
	factory_fill();
	md9600_pa_tune_load();
	CHECK(md9600_pa_tune_own(MD9600_UHF) == NULL && apc(uhf_hz(0), 1) == 65 * 16);
}
#endif

int main(void)
{
#if CONFIG_PA_TUNE
	test_description();
	test_factory_view();
	test_first_min();
	test_set();
	test_load();
#else
	test_off();
#endif
	printf("md9600PaTuneTest%s: %s (%d failures)\n", CONFIG_PA_TUNE ? "" : " (off)", failures ? "FAILED" : "passed",
	       failures);
	return failures ? 1 : 0;
}
