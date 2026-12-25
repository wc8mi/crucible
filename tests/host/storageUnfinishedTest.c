// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// storage_unfinished (core/storage): after a save that failed at any flash call, what it says of each sector against
// what happened to that sector. While the radio runs a sector counts from its first erase or program until the entry is
// finished; after a start all sectors of the entry do; an entry that can't be read makes every range unknown. On a
// plain NOR flash and on one that replaces a sector in one step.
#include <stdio.h>
#include <string.h>
#include "storage/storage.h"
#include "sim/sim_flash.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { \
	if (failures++ < 20) printf("FAIL %s:%d: %s (%s)\n", __FILE__, __LINE__, #cond, where); } } while (0)
static char where[80] = "";

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

#define FLASH_SIZE	0x40000u
#define SECTORS		(FLASH_SIZE / STORAGE_SECTOR)
#define J0		0x19000u
#define J1		0x1A000u
#define TARGET		0x3000u
#define OTHER		0x6000u

static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x2000u, .journal_addr = J0,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = FLASH_SIZE,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
};

// The simulated flash with a note of the sectors erased or programmed
static bool touched[SECTORS];
static hal_flash_t flash;

static bool t_write(uint32_t addr, const void *buf, uint32_t len)
{
	for (uint32_t s = addr / STORAGE_SECTOR; s <= (addr + len - 1u) / STORAGE_SECTOR; s++) {
		touched[s] = true;
	}
	return sim_flash.write(addr, buf, len);
}

static bool t_erase(uint32_t addr)
{
	touched[addr / STORAGE_SECTOR] = true;
	return sim_flash.erase(addr);
}

static bool t_replace(uint32_t addr, const void *data)
{
	memcpy(&sim_flash_data[addr], data, STORAGE_SECTOR);
	return true;
}

const board_t board = { .name = "test", .flash = &flash };

static uint8_t old_a[STORAGE_SECTOR], old_b[STORAGE_SECTOR], neu[STORAGE_SECTOR];

static void begin(bool replaces)
{
	sim_flash_create(FLASH_SIZE, &map);
	flash = sim_flash;
	flash.write = t_write;
	flash.erase = t_erase;
	flash.replace = replaces ? t_replace : NULL;
	for (unsigned i = 0; i < STORAGE_SECTOR; i++) {
		old_a[i] = (uint8_t)(i * 7u + 1u);
		old_b[i] = (uint8_t)(i * 5u + 2u);
		neu[i] = (uint8_t)(i * 3u + 9u);
	}
	CHECK(storage_init());
	CHECK(storage_sector_write(TARGET, old_a) && storage_sector_write(TARGET + STORAGE_SECTOR, old_b));
	CHECK(storage_write(OTHER, "first", 5));
	memset(touched, 0, sizeof touched);
}

typedef enum { WHOLE_SECTOR, SMALL, ACROSS, KINDS } save_t;
static const struct { uint32_t at, len; } save_of[KINDS] = {
	{ TARGET, STORAGE_SECTOR }, { TARGET + 0x200u, 56u }, { TARGET + STORAGE_SECTOR - 20u, 56u },
};

static bool save(save_t k)
{
	return k == WHOLE_SECTOR ? storage_sector_write(TARGET, neu) : storage_write(save_of[k].at, neu, save_of[k].len);
}

static storage_range_t of(uint32_t sector) { return storage_unfinished(sector, STORAGE_SECTOR); }

// A sector of the target is its old content or its new one, to the last byte
static bool whole(save_t k, unsigned n)
{
	uint8_t want[2u * STORAGE_SECTOR];
	const uint8_t *now = &sim_flash_data[TARGET + n * STORAGE_SECTOR];
	const uint8_t *was = n != 0 ? old_b : old_a;
	memcpy(want, old_a, STORAGE_SECTOR);
	memcpy(&want[STORAGE_SECTOR], old_b, STORAGE_SECTOR);
	memcpy(&want[save_of[k].at - TARGET], neu, save_of[k].len);
	return memcmp(now, was, STORAGE_SECTOR) == 0 || memcmp(now, &want[n * STORAGE_SECTOR], STORAGE_SECTOR) == 0;
}

static bool all_whole(void)
{
	return !storage_pending() && storage_unfinished(0, FLASH_SIZE) == STORAGE_WHOLE &&
	       storage_unfinished(0, 0) == STORAGE_WHOLE;
}

typedef enum { ONE_CALL, READS_FROM, FAULTS } fault_t;

// The save with a fault at call n: the radio goes on, then saves again; or it starts again
static bool one(bool replaces, save_t k, fault_t f, uint32_t n, bool restart)
{
	snprintf(where, sizeof where, "replace %d save %d fault %d at %u restart %d", replaces, k, f, (unsigned)n, restart);
	begin(replaces);
	if (f == ONE_CALL) {
		sim_flash_fault(SIM_FAIL, n);
	} else {
		sim_flash_fail_reads(n, UINT32_MAX);
	}
	bool ok = save(k);
	bool hit = f == ONE_CALL ? sim_flash_faulted() : sim_flash_unread() != 0;
	sim_flash_fault(SIM_NO_FAULT, 0);
	sim_flash_fail_reads(0, 0);
	if (!hit) {
		CHECK(ok && all_whole());
		return false;
	}
	const bool entry = !(replaces && k == WHOLE_SECTOR);
	bool part = false;
	for (unsigned i = 0; i < SECTORS; i++) {
		uint32_t at = i * STORAGE_SECTOR;
		if (at == J0 || at == J1) {
			continue;
		}
		CHECK(of(at) == (entry && storage_pending() && touched[i] ? STORAGE_UNFINISHED : STORAGE_WHOLE));
		part |= of(at) == STORAGE_UNFINISHED;
	}
	CHECK(entry || !storage_pending());
	for (unsigned i = 0; i < 2u; i++) {
		CHECK(whole(k, i) || of(TARGET + i * STORAGE_SECTOR) == STORAGE_UNFINISHED);
	}
	CHECK(storage_unfinished(0, 0) == STORAGE_WHOLE);
	if (part) {
		// Its first and last byte, and the one before and after
		uint32_t from = of(TARGET) == STORAGE_UNFINISHED ? TARGET : TARGET + STORAGE_SECTOR;
		uint32_t to = of(TARGET + STORAGE_SECTOR) == STORAGE_UNFINISHED ? TARGET + 2u * STORAGE_SECTOR :
									       TARGET + STORAGE_SECTOR;
		CHECK(storage_unfinished(from, 1) == STORAGE_UNFINISHED && storage_unfinished(from - 1u, 1) == STORAGE_WHOLE);
		CHECK(storage_unfinished(to - 1u, 1) == STORAGE_UNFINISHED && storage_unfinished(to, 1) == STORAGE_WHOLE);
		CHECK(storage_unfinished(from - 1u, 2) == STORAGE_UNFINISHED);
		// The entry's header can't be read any more: the save is refused, the answers stay
		storage_range_t was[SECTORS];
		for (unsigned i = 0; i < SECTORS; i++) {
			was[i] = of(i * STORAGE_SECTOR);
		}
		sim_flash_bad_read(J0, 24u);
		CHECK(!storage_write(OTHER, "again", 5));
		for (unsigned i = 0; i < SECTORS; i++) {
			CHECK(of(i * STORAGE_SECTOR) == was[i]);
		}
		sim_flash_bad_read(0, 0);
		// Nor does another save that can't finish it change them, but for a sector it starts on. (With every byte of
		// the target there already, that save does finish it: nothing is left to program on the bad sectors.)
		sim_flash_bad_range(from, to - from);
		if (storage_write(OTHER, "again", 5)) {
			CHECK(all_whole() && whole(k, 0) && whole(k, 1));
		} else {
			for (unsigned i = 0; i < SECTORS; i++) {
				bool started = i == TARGET / STORAGE_SECTOR + 1u && touched[i];
				CHECK(of(i * STORAGE_SECTOR) == (started ? STORAGE_UNFINISHED : was[i]));
			}
		}
		CHECK(of(OTHER) == STORAGE_WHOLE);
		sim_flash_bad_range(0, 0);
	}
	if (restart) {
		// The start can't read the header: any range may be the one
		sim_flash_bad_read(J0, 24u);
		(void)storage_init();
		if (storage_pending()) {
			CHECK(of(OTHER) == STORAGE_UNKNOWN && storage_unfinished(0, 0) == STORAGE_UNKNOWN);
		}
		sim_flash_bad_read(0, 0);
		CHECK(storage_init() && all_whole());
	}
	CHECK(storage_write(OTHER, "again", 5));
	CHECK(all_whole() && whole(k, 0) && whole(k, 1));
	return true;
}

static void test_each_call(void)
{
	for (unsigned replaces = 0; replaces < 2u; replaces++) {
		for (save_t k = 0; k < KINDS; k++) {
			for (fault_t f = 0; f < FAULTS; f++) {
				for (unsigned restart = 0; restart < 2u; restart++) {
					uint32_t n = 0;
					while (one(replaces != 0, k, f, n, restart != 0)) {
						n++;
					}
					CHECK(n > 4u);
				}
			}
		}
	}
}

// A start that can't finish an entry of two sectors: both count, and no other. Then it is given up
static void test_start(void)
{
	snprintf(where, sizeof where, "start");
	begin(false);
	CHECK(storage_init() && all_whole());		// the last entry is retired
	sim_flash_bad_range(TARGET, STORAGE_SECTOR);
	CHECK(!save(ACROSS) && of(TARGET) == STORAGE_UNFINISHED && of(TARGET + STORAGE_SECTOR) == STORAGE_WHOLE);
	for (unsigned i = 0; i < 4u; i++) {
		(void)storage_init();
		CHECK(storage_pending() && of(TARGET) == STORAGE_UNFINISHED);
		CHECK(of(TARGET + STORAGE_SECTOR) == STORAGE_UNFINISHED && of(OTHER) == STORAGE_WHOLE);
		CHECK(of(TARGET - STORAGE_SECTOR) == STORAGE_WHOLE && of(TARGET + 2u * STORAGE_SECTOR) == STORAGE_WHOLE);
	}
	// Given up at a save after them. Nothing says from there on that the sector is half done: storage.h, stats.dropped
	storage_stats_t st;
	storage_job_poll();
	CHECK(storage_write(OTHER, "later", 5));
	storage_get_stats(&st);
	CHECK(st.dropped == 1 && all_whole() && !whole(ACROSS, 0));
}

// A flash with no entry, and one whose journal's own sectors are bad: no sector of the codeplug counts
static void test_journal_bad(void)
{
	snprintf(where, sizeof where, "journal bad");
	sim_flash_create(FLASH_SIZE, &map);
	flash = sim_flash;
	CHECK(storage_init() && all_whole());
	for (save_t k = 0; k < KINDS; k++) {
		for (uint32_t j = J0; j <= J1; j += STORAGE_SECTOR) {
			begin(false);
			sim_flash_bad_range(j, STORAGE_SECTOR);
			for (unsigned i = 0; i < 3u; i++) {
				CHECK(!save(k) && storage_unfinished(0, FLASH_SIZE) == STORAGE_WHOLE);
			}
			sim_flash_bad_range(0, 0);
			CHECK(save(k) && all_whole() && sim_flash_data[save_of[k].at] == neu[0]);
		}
	}
}

int main(void)
{
	test_each_call();
	test_start();
	test_journal_bad();
	sim_flash_free();
	printf("storageUnfinishedTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
