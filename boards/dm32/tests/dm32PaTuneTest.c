// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV power tuning (pa_tune_dm32.c) on the Baofeng calibration reader (baofeng_cal.c) with a synthetic image and a
// RAM flash: the description (rows, points, range from the floor and the high row or the radio's cap, the fixed
// 500 mW level, UHF's unused low and mid rows), the factory values, tables refused for range, an unused row or order
// with nothing stored, a stored table laid over the factory rows and the levels made from it, the record read back at
// start-up, the store failing, back to factory, a stored table that no longer passes ignored, no calibration and no
// flash. Built with no cap of its own, with -DTEST_CAP, and with the switch off (dm32PaTuneTestOff).
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "pa_tune_dm32.h"
#include "power_levels.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#if !CONFIG_PA_TUNE
#define TEST_NAME	"dm32PaTuneTestOff"
#elif TEST_CAP
#define TEST_NAME	"dm32PaTuneTestCap"
#define VHF_MAX		180	// DM32_PA_TUNE_MAX_VHF from the build
#define UHF_MAX		170
#else
#define TEST_NAME	"dm32PaTuneTest"
#define VHF_MAX		193	// the VHF high row's top: 189 + 4
#define UHF_MAX		176	// the UHF high row's top at point 0
#endif

// The record's CRC-32 (storage.c's, which needs the whole storage layer)
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len);
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	const uint8_t *p = buf;
	crc = ~crc;
	while (len-- > 0) {
		crc ^= *p++;
		for (int k = 0; k < 8; k++) {
			crc = (crc >> 1) ^ (0xEDB88320u & (0u - (crc & 1u)));
		}
	}
	return ~crc;
}

enum { VHF = BF_CAL_VHF, UHF = BF_CAL_UHF, LOW = 0, MID = 1, HIGH = 2 };
#define N	(BF_CAL_PA_ROWS * BF_CAL_PA_POINTS)
#define NONE	PA_TUNE_NONE

// A RAM data flash around the power tuning sector: erase to 0xFF, a write clears bits as NOR does
static uint8_t mem[DM32_PA_SECTOR_SIZE];
static bool write_fails;
static int writes;

static bool in_sector(uint32_t addr, uint32_t len)
{
	return addr >= DM32_PA_SECTOR && addr + len <= DM32_PA_SECTOR + DM32_PA_SECTOR_SIZE;
}
static bool f_read(uint32_t addr, void *buf, uint32_t len)
{
	if (!in_sector(addr, len)) {
		return false;
	}
	memcpy(buf, &mem[addr - DM32_PA_SECTOR], len);
	return true;
}
static bool f_write(uint32_t addr, const void *buf, uint32_t len)
{
	writes++;
	if (write_fails || !in_sector(addr, len)) {
		return false;
	}
	for (uint32_t i = 0; i < len; i++) {
		mem[addr - DM32_PA_SECTOR + i] &= ((const uint8_t *)buf)[i];
	}
	return true;
}
static bool f_erase(uint32_t addr)
{
	if (addr != DM32_PA_SECTOR) {
		return false;
	}
	memset(mem, 0xFF, sizeof mem);
	return true;
}
static hal_flash_t flash = {
	.size = 0x1000000u, .erase_size = DM32_PA_SECTOR_SIZE, .read = f_read, .write = f_write, .erase = f_erase,
};

#if CONFIG_PA_TUNE

static const hal_pa_tune_t *pt = &dm32_pa_tune;

// A calibration image: UHF low 92 + i, mid 123 + i, high uhf_high - i; VHF low 86 + i, mid vhf_mid - i, high 189 + i
// (176 and 116: about the measured radio's rows, as dm32PowerTest)
static void calibrate(uint8_t uhf_high, uint8_t vhf_mid)
{
	uint8_t img[BF_CAL_LEN];
	memset(img, 0, sizeof img);
	for (int i = 0; i < 5; i++) {
		img[0x40 + i] = (uint8_t)(92 + i);
		img[0x45 + i] = (uint8_t)(123 + i);
		img[0x4A + i] = (uint8_t)(uhf_high - i);
		img[0xD0 + i] = (uint8_t)(86 + i);
		img[0xD5 + i] = (uint8_t)(vhf_mid - i);
		img[0xDA + i] = (uint8_t)(189 + i);
	}
	bf_cal_set_image(img, true);
}

// A band's table with every value NONE but the ones given
static void table(uint16_t *t)
{
	for (unsigned i = 0; i < N; i++) {
		t[i] = NONE;
	}
}

static bool sector_blank(void)
{
	for (unsigned i = 0; i < sizeof mem; i++) {
		if (mem[i] != 0xFFu) {
			return false;
		}
	}
	return true;
}

static void start(void)
{
	memset(mem, 0xFF, sizeof mem);
	write_fails = false;
	writes = 0;
	calibrate(176, 116);
	dm32_pa_tune_load(&flash);
}

static void test_describe(void)
{
	start();
	CHECK(pt->rows == 3 && pt->band_count == 2 && pt->levels == DM32_POWER_LEVELS);
	CHECK(strcmp(pt->row_names[LOW], "Low") == 0 && strcmp(pt->row_names[HIGH], "High") == 0);
	CHECK(strcmp(pt->bands[VHF].name, "VHF") == 0 && strcmp(pt->bands[UHF].name, "UHF") == 0);
	CHECK(pt->bands[VHF].points == 5 && pt->bands[VHF].point_hz[0] == 136000000u &&
	      pt->bands[VHF].point_hz[1] == 145500000u && pt->bands[VHF].point_hz[4] == 174000000u);
	CHECK(pt->bands[UHF].point_hz[0] == 400000000u && pt->bands[UHF].point_hz[4] == 470000000u);
	// The floor in row bytes, rounded up: 925 on VHF, 877 at 480 MHz
	CHECK(pt->bands[VHF].min == 58 && pt->bands[UHF].min == 55);
	CHECK(pt->bands[VHF].first_min == 0 && pt->bands[UHF].first_min == 0);	// no first-row rule
	CHECK(pt->bands[VHF].max == VHF_MAX && pt->bands[UHF].max == UHF_MAX);
	CHECK(pt->level_fixed(0) && !pt->level_fixed(1) && !pt->level_fixed(4));
	for (uint8_t r = 0; r < 3; r++) {
		CHECK(pt->row_used(VHF, r));
		CHECK(pt->row_used(UHF, r) == (r == HIGH));
	}
	CHECK(pt->factory(UHF, LOW, 0) == 92 && pt->factory(UHF, HIGH, 4) == 172 && pt->factory(VHF, MID, 4) == 112);
	CHECK(pt->factory(2, 0, 0) == NONE && pt->factory(VHF, 3, 0) == NONE && pt->factory(VHF, 0, 5) == NONE);
	CHECK(pt->own(VHF, LOW, 0) == NONE && !pt->ignored(VHF) && !pt->ignored(UHF));
	// The levels as power_levels.h gives them on the factory rows
	CHECK(pt->level_drive(UHF, 2, 0) == dm32_floor_drive(435000000u));
	CHECK(pt->level_drive(VHF, 2, 3) == dm32_level_drive_at(155000000u, 3));
	CHECK(pt->level_drive(VHF, 0, 5) == NONE && pt->level_drive(VHF, 5, 0) == NONE);
}

static void test_refused(void)
{
	uint16_t t[N];
	start();
	table(t);
	t[LOW * 5 + 0] = 57;	// under the VHF min
	CHECK(pt->set(VHF, t) == PA_TUNE_RANGE);
	table(t);
	t[HIGH * 5 + 0] = VHF_MAX + 1;
	CHECK(pt->set(VHF, t) == PA_TUNE_RANGE);
	table(t);
	t[LOW * 5 + 1] = 100;	// a UHF row no level uses: in range, but refused
	CHECK(pt->set(UHF, t) == PA_TUNE_RANGE);
	table(t);
	t[MID * 5 + 2] = 80;	// VHF mid under the factory low (88)
	CHECK(pt->set(VHF, t) == PA_TUNE_ORDER);
	table(t);
	t[LOW * 5 + 3] = 113;	// low at the factory mid (116 - 3)
	CHECK(pt->set(VHF, t) == PA_TUNE_ORDER);
	CHECK(pt->set(2, t) == PA_TUNE_RANGE);
	CHECK(writes == 0 && sector_blank() && pt->own(VHF, LOW, 3) == NONE);
}

static void test_store(void)
{
	uint16_t t[N];
	bf_cal_power_points_t p;
	start();
	uint16_t uhf_l1 = pt->level_drive(UHF, 0, 1), vhf_l1 = pt->level_drive(VHF, 0, 1);
	uint16_t uhf_l0 = pt->level_drive(UHF, 0, 0);
	// UHF high under the factory mid: only high is in use there, so the order of low and mid doesn't matter
	table(t);
	t[HIGH * 5 + 0] = 120;
	CHECK(pt->set(UHF, t) == PA_TUNE_OK);
	CHECK(pt->own(UHF, HIGH, 0) == 120 && pt->own(UHF, HIGH, 1) == NONE && pt->own(UHF, LOW, 0) == NONE);
	CHECK(bf_cal_power_held(400000000u, &p) && p.high == 120u * 16u && p.low == 92u * 16u);
	CHECK(pt->level_drive(UHF, 0, 1) < uhf_l1 && pt->level_drive(UHF, 0, 0) == uhf_l0);
	CHECK(pt->level_drive(UHF, 0, 4) == 120u * 16u);
	// VHF low lower at 136 MHz: level 1 is a place on it
	table(t);
	t[LOW * 5 + 0] = 70;
	CHECK(pt->set(VHF, t) == PA_TUNE_OK);
	CHECK(bf_cal_power_held(136000000u, &p) && p.low == 70u * 16u && p.mid == 116u * 16u);
	CHECK(pt->level_drive(VHF, 0, 1) < vhf_l1);
	CHECK(pt->own(UHF, HIGH, 0) == 120);	// the other band kept
	// Read back at start-up
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(VHF, LOW, 0) == 70 && pt->own(UHF, HIGH, 0) == 120 && !pt->ignored(VHF) && !pt->ignored(UHF));
	CHECK(bf_cal_power_held(400000000u, &p) && p.high == 120u * 16u);
	// The store failing: nothing changes
	write_fails = true;
	table(t);
	t[HIGH * 5 + 0] = 130;
	CHECK(pt->set(UHF, t) == PA_TUNE_STORE && pt->own(UHF, HIGH, 0) == 120);
	CHECK(!pt->clear() && pt->own(VHF, LOW, 0) == 70);
	write_fails = false;
	// Back to factory, also after a restart
	CHECK(pt->clear());
	CHECK(pt->own(VHF, LOW, 0) == NONE && pt->own(UHF, HIGH, 0) == NONE);
	CHECK(bf_cal_power_held(400000000u, &p) && p.high == 176u * 16u);
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(UHF, HIGH, 0) == NONE && pt->level_drive(UHF, 0, 1) == uhf_l1);
}

// Records the radio can't trust: a write cut short (its tail still erased) or a payload bit gone bad. record_sector skips
// a record whose CRC fails, so the record before it counts, the next save goes after the bad one, and with none left
// the factory rows apply
#define REC	(4u + DM32_PA_TUNE_BYTES + 4u)
static void uhf_high(uint16_t v)
{
	uint16_t t[N];
	table(t);
	t[HIGH * 5 + 0] = v;
	CHECK(pt->set(UHF, t) == PA_TUNE_OK);
}
static void test_torn(void)
{
	bf_cal_power_points_t p;
	start();
	uhf_high(120);	// slot 0
	uhf_high(130);	// slot 1
	CHECK(mem[REC - 1u] != 0xFFu && mem[2u * REC] == 0xFFu);	// two records, the third slot blank
	// slot 1 cut short: its CRC and the last payload bytes never written
	memset(&mem[2u * REC - 8u], 0xFF, 8u);
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(UHF, HIGH, 0) == 120 && !pt->ignored(UHF));
	CHECK(bf_cal_power_held(400000000u, &p) && p.high == 120u * 16u);
	// the next save goes after the torn record, and counts
	uhf_high(140);
	CHECK(mem[2u * REC] == 'D' && mem[2u * REC - 1u] == 0xFFu);
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(UHF, HIGH, 0) == 140);
	// a bit gone in the newest payload (NOR loses a 1): the CRC fails, the one before counts
	mem[2u * REC + 4u + BF_CAL_UHF * N + HIGH * 5u] &= 0x7Fu;
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(UHF, HIGH, 0) == 120);
	// every record bad: the factory rows, nothing shown as stored or ignored
	mem[0] = 0x00u;	// slot 0's magic; slot 1 is the torn one, slot 2 the bad bit
	dm32_pa_tune_load(&flash);
	CHECK(pt->own(UHF, HIGH, 0) == NONE && !pt->ignored(UHF) && !pt->ignored(VHF));
	CHECK(bf_cal_power_held(400000000u, &p) && p.high == 176u * 16u);
}

// A UHF high row under the 500 mW floor at 400 MHz (1085 = 67.8 row bytes): 55-67 can be stored (the min is the floor at
// the band's top) and every level there takes the floor; from 68 the top level is over it (hardware-dm32.md 11.5)
static void test_uhf_floor(void)
{
	uint16_t floor = dm32_floor_drive(400000000u);
	start();
	CHECK(pt->bands[UHF].min == 55);
	uhf_high(67);
	for (uint8_t l = 0; l < DM32_POWER_LEVELS; l++) {
		CHECK(pt->level_drive(UHF, 0, l) == floor);
	}
	uhf_high(68);
	CHECK(pt->level_drive(UHF, 0, DM32_POWER_LEVELS - 1u) > floor && pt->level_drive(UHF, 0, 1) == floor);
}

// A stored table that no longer passes: the factory mid row now as low as the stored low (a new calibration)
static void test_ignored(void)
{
	uint16_t t[N];
	bf_cal_power_points_t p;
	start();
	table(t);
	t[LOW * 5 + 0] = 100;
	CHECK(pt->set(VHF, t) == PA_TUNE_OK);
	calibrate(176, 100);
	dm32_pa_tune_load(&flash);
	CHECK(pt->ignored(VHF) && !pt->ignored(UHF));
	CHECK(bf_cal_power_held(136000000u, &p) && p.low == 86u * 16u);
	CHECK(pt->own(VHF, LOW, 0) == 100);	// still shown, so it can be corrected
	CHECK(pt->clear() && !pt->ignored(VHF));
}

static void test_no_calibration(void)
{
	uint16_t t[N];
	uint8_t none[BF_CAL_LEN] = { 0 };
	start();
	bf_cal_set_image(none, false);
	dm32_pa_tune_load(&flash);
	CHECK(pt->bands[VHF].max == 0 && pt->bands[UHF].max == 0);
	CHECK(pt->factory(VHF, LOW, 0) == NONE);
	table(t);
	t[HIGH * 5 + 0] = 60;
	CHECK(pt->set(UHF, t) == PA_TUNE_RANGE && writes == 0);
	CHECK(pt->level_drive(UHF, 0, 0) == dm32_floor_drive(400000000u));
}

static void test_no_flash(void)
{
	uint16_t t[N];
	hal_flash_t odd = flash;
	odd.erase_size = 0x10000u;	// not the 4 KB sector the record needs
	calibrate(176, 116);
	memset(mem, 0xFF, sizeof mem);
	dm32_pa_tune_load(NULL);
	table(t);
	t[HIGH * 5 + 0] = 120;
	CHECK(pt->set(UHF, t) == PA_TUNE_STORE && pt->own(UHF, HIGH, 0) == NONE);
	dm32_pa_tune_load(&odd);
	CHECK(pt->set(UHF, t) == PA_TUNE_STORE && sector_blank());
}

#endif

int main(void)
{
#if CONFIG_PA_TUNE
	test_describe();
	test_refused();
	test_store();
	test_torn();
	test_uhf_floor();
	test_ignored();
	test_no_calibration();
	test_no_flash();
#else
	dm32_pa_tune_load(&flash);	// the stub: nothing read
	(void)writes;
	(void)write_fails;
#endif
	if (failures) {
		printf("%s: %d failures\n", TEST_NAME, failures);
		return 1;
	}
	printf("%s: all passed\n", TEST_NAME);
	return 0;
}
