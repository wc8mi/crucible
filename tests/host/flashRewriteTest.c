// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The data flash rewrite test (core/storage/flash_rewrite_test.c, docs/spec/flash-rewrite-test.md) and its debug link
// command on the simulated NOR flash, with the map of a board that has the test. Every write and erase is watched: one
// outside the test sector fails the test. A chip that behaves passes; one that changes a byte, a neighbor or ignores
// a second write fails and stays failed. Foreign data is never erased but by DISCARD. Power cuts: in the marker, in
// an erase and in the middle of a run; built again with FLASH_REWRITE_CUTS and small counts, at every single unit.
#include <stdio.h>
#include <string.h>
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "sim/sim_flash.h"
#include "hal_time.h"
#include "storage/storage.h"
// The module itself, not its object: a restart of the radio clears its RAM (t)
#include "../../core/storage/flash_rewrite_test.c"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define NATIVE	0xF00000u
#define SECTOR	0xFFE000u

static hal_flash_map_t map = {
	.native_addr = NATIVE, .native_size = 0x100000u, .settings_addr = 0x711000u, .settings_size = 0x8000u,
	.journal_addr = 0x719000u, .openfw_eeprom = 0x700000u, .openfw_flash = 0x720000u, .openfw_end = 0xE00000u,
	.satellite_addr = 0x71B000u, .satellite_size = 0x3000u, .voice_addr = 0xE00000u, .voice_size = 0xFF000u,
	.theme_addr = 0xEFF000u, .theme_size = 0x1000u,
};

static uint32_t now;

uint32_t hal_millis(void)
{
	return now++;
}

static int locked;
static uint32_t unlocked;		// writes and erases without the storage lock

void storage_lock(void)
{
	locked++;
}

void storage_unlock(void)
{
	locked--;
}

// --- The watched flash ---

static hal_flash_t chip;
const board_t board = { .name = "test", .flash = &chip };
static uint32_t jedec = 0xC84018u;
static uint32_t outside, vendor;	// writes and erases outside the sector; reads and writes of 0x71E000-0x71FFFF
static bool watching;
static uint32_t writes;
static uint32_t ignore_write;		// the n-th write does nothing; 0: none
static uint32_t flip_after, flip_at;	// after the n-th write one bit at an address changes; 0: none

static uint32_t chip_jedec(void)
{
	return jedec;
}

static void watch(uint32_t addr, uint32_t len)
{
	if (!watching) {
		return;
	}
	if (addr < SECTOR || len > 4096u || addr + len > SECTOR + 4096u) {
		outside++;
	}
	unlocked += locked == 1 ? 0u : 1u;
}

static bool chip_read(uint32_t addr, void *buf, uint32_t len)
{
	if (watching && addr < 0x720000u && addr + len > 0x71E000u) {
		vendor++;
	}
	return sim_flash.read(addr, buf, len);
}

static bool chip_write(uint32_t addr, const void *buf, uint32_t len)
{
	watch(addr, len);
	writes += watching ? 1u : 0u;
	bool ok = watching && writes == ignore_write ? true : sim_flash.write(addr, buf, len);
	if (watching && writes == flip_after) {
		sim_flash_data[flip_at] ^= 0x10u;
	}
	return ok;
}

#ifndef FLASH_REWRITE_CUTS
static bool chip_replace(uint32_t addr, const void *data)
{
	return chip_write(addr, data, 4096u);
}
#endif

static bool chip_erase(uint32_t addr)
{
	watch(addr, 4096u);
	return sim_flash.erase(addr);
}

// --- The radio ---

static void restart(void)
{
	sim_flash_power_on();
	memset(&t, 0, sizeof(t));
	// The settings store and the journal look at their own areas, and mark a new flash
	watching = false;
	storage_init();
	watching = true;
}

static void fresh(void)
{
	sim_flash_free();
	sim_flash_create(16u * 1024u * 1024u, &map);
	chip = sim_flash;
	chip.read = chip_read;
	chip.write = chip_write;
	chip.erase = chip_erase;
	chip.jedec = chip_jedec;
	jedec = 0xC84018u;
	ignore_write = flip_after = writes = 0;
	restart();
}

static uint8_t reply[DL_REPLY_MAX];

static uint8_t dl(const uint8_t *req, uint16_t len, size_t *n)
{
	*n = debuglink_cmd_flash_rewrite(req, len, reply, sizeof(reply) - 1u);
	reply[*n] = 0;
	return reply[0];
}

// Read the sector out as the host tool does, over the debug link
static void save(void)
{
	size_t n;
	for (uint32_t off = 0; off < 4096u; off += 256u) {
		uint8_t req[5] = { DL_FLASH_REWRITE_OP_READ, (uint8_t)off, (uint8_t)(off >> 8), 0, 1 };
		CHECK(dl(req, sizeof(req), &n) == DL_ST_OK && n == 257u);
		CHECK(memcmp(reply + 1, sim_flash_data + SECTOR + off, 256u) == 0);
	}
}

static void run(void)
{
	while (t.job != FRT_JOB_NONE) {
		flash_rewrite_poll();
	}
}

static flash_rewrite_status_t job(flash_rewrite_job_t j)
{
	flash_rewrite_status_t s;
	CHECK(flash_rewrite_request(j, 1700000000u));
	run();
	flash_rewrite_status(&s);
	return s;
}

static flash_rewrite_status_t saved_job(flash_rewrite_job_t j)
{
	save();
	return job(j);
}

static flash_rewrite_holds_t holds(void)
{
	flash_rewrite_status_t s;
	flash_rewrite_status(&s);
	return s.holds;
}

#ifndef FLASH_REWRITE_CUTS
static bool sector_blank(void)
{
	return all_ff(sim_flash_data + SECTOR, 4096u);
}

// A refused job writes and erases nothing
static void refused(flash_rewrite_job_t j, flash_rewrite_refused_t why)
{
	static uint8_t before[4096];
	uint32_t units = sim_flash_units();
	memcpy(before, sim_flash_data + SECTOR, sizeof(before));
	flash_rewrite_status_t s = job(j);
	if (s.refused != why) {
		printf("job %d: refused %d, not %d\n", j, s.refused, why);
	}
	CHECK(s.refused == why && s.result == FRT_RESULT_NONE);
	CHECK(sim_flash_units() == units && memcmp(before, sim_flash_data + SECTOR, sizeof(before)) == 0);
}

static void good_chip(void)
{
	fresh();
	flash_rewrite_status_t s;
	flash_rewrite_status(&s);
	CHECK(s.sector == SECTOR && s.jedec == 0xC84018u && s.holds == FRT_HOLDS_BLANK && s.not_ff == 0u && !s.saved);
	refused(FRT_JOB_START, FRT_REFUSED_NOT_SAVED);
	save();
	refused(FRT_JOB_CHECK, FRT_REFUSED_CONTENT);
	s = job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_WAITING && s.holds == FRT_HOLDS_WAITING && s.round == FLASH_REWRITE_ROUNDS + 1u);
	CHECK(s.written_at == 1700000000u && !s.restarted && !s.saved && s.not_ff > 1000u && s.shown == 8u);
	CHECK(s.first_at[0] == 0u && s.first_value[0] == 'C');
	CHECK(s.erases == FLASH_REWRITE_ROUNDS + 1u && sim_flash_erases(SECTOR) == FLASH_REWRITE_ROUNDS + 1u);
	// Each round: marker, 5 pages, zeros, 64 bytes 100 times, 4 bytes twice, half a page again; then the wait record
	CHECK(s.writes == (FLASH_REWRITE_ROUNDS + 1u) * (1u + 5u + 1u + 6400u + 2u + 1u) + 1u && s.writes == writes);
	refused(FRT_JOB_CHECK, FRT_REFUSED_NOT_SAVED);
	save();
	refused(FRT_JOB_CHECK, FRT_REFUSED_NOT_RESTARTED);
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);	// a waiting pattern is not started over
	refused(FRT_JOB_CLEAN, FRT_REFUSED_CONTENT);
	restart();
	save();
	jedec = 0x684018u;
	refused(FRT_JOB_CHECK, FRT_REFUSED_OTHER_CHIP);
	jedec = 0xC84018u;
	s = job(FRT_JOB_CHECK);
	CHECK(s.result == FRT_RESULT_PASS && s.holds == FRT_HOLDS_PASSED && s.erases == 0u && s.writes == 1u);
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	s = job(FRT_JOB_CLEAN);
	CHECK(s.result == FRT_RESULT_CLEANED && s.holds == FRT_HOLDS_BLANK && sector_blank());
	CHECK(saved_job(FRT_JOB_START).result == FRT_RESULT_WAITING);
}

static void refusals(void)
{
	flash_rewrite_status_t s;
	// Foreign data, one byte of it at the far end
	fresh();
	sim_flash_data[SECTOR + 4095u] = 0x7Fu;
	flash_rewrite_status(&s);
	CHECK(s.holds == FRT_HOLDS_OTHER && s.not_ff == 1u && s.first_at[0] == 4095u && s.first_value[0] == 0x7Fu);
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	refused(FRT_JOB_CHECK, FRT_REFUSED_CONTENT);
	refused(FRT_JOB_CLEAN, FRT_REFUSED_CONTENT);
	// Discard wants the sector on file too
	restart();
	refused(FRT_JOB_DISCARD, FRT_REFUSED_NOT_SAVED);
	s = saved_job(FRT_JOB_DISCARD);
	CHECK(s.result == FRT_RESULT_CLEANED && s.holds == FRT_HOLDS_BLANK && sector_blank());
	// A radio with a native codeplug, whatever the job
	fresh();
	save();
	uint32_t magic = STORAGE_NATIVE_MAGIC;
	memcpy(sim_flash_data + NATIVE, &magic, sizeof(magic));
	refused(FRT_JOB_START, FRT_REFUSED_SECTOR);
	refused(FRT_JOB_DISCARD, FRT_REFUSED_SECTOR);
	// A flash that remaps its blocks
	fresh();
	save();
	chip.replace = chip_replace;
	refused(FRT_JOB_START, FRT_REFUSED_SECTOR);
	chip.replace = NULL;
	jedec = 0;
	refused(FRT_JOB_START, FRT_REFUSED_NO_ID);
	// Each area of the map laid over the sector
	hal_flash_map_t good = map;
	for (int i = 0; i < 10; i++) {
		map = good;
		switch (i) {
		case 0: map.settings_addr = 0xFF8000u; break;
		case 1: map.journal_addr = 0xFFD000u; break;
		case 2: map.openfw_eeprom = 0xFF0000u; break;
		case 3: map.openfw_end = 0x1000000u; break;
		case 4: map.satellite_addr = 0xFFC000u; break;
		case 5: map.voice_size = 0x200000u; break;
		case 6: map.theme_addr = SECTOR; break;
		case 7: map.calibration_addr = SECTOR + 0xFFFu; map.calibration_size = 1; break;
		case 8: map.staging_addr = 0xF00000u; map.staging_size = 0x100000u; break;
		default: map.native_size = 0x200000u; break;	// past the end of the chip
		}
		fresh();
		uint32_t a;
		CHECK(!test_sector(&a));
		t.saved = 0xFFFFu;
		refused(FRT_JOB_START, FRT_REFUSED_SECTOR);
		refused(FRT_JOB_DISCARD, FRT_REFUSED_SECTOR);
	}
	map = good;
}

// The failure is on the flash and stays: no start wipes it, before or after a restart
static void stays_failed(void)
{
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	restart();
	CHECK(holds() == FRT_HOLDS_FAILED);
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	refused(FRT_JOB_CHECK, FRT_REFUSED_CONTENT);
	flash_rewrite_status_t s = job(FRT_JOB_CLEAN);
	CHECK(s.result == FRT_RESULT_CLEANED && sector_blank());
}

static void bad_chip(void)
{
	flash_rewrite_status_t s;
	// The zeros over the pattern do nothing (the 7th write)
	fresh();
	ignore_write = 7;
	s = saved_job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_DIFFERS && s.holds == FRT_HOLDS_FAILED && s.diff_want == 0u && s.round == 1u);
	CHECK(s.diff_at >= 256u && s.diff_at < 384u && s.diff_step == STEP_ZERO);
	stays_failed();
	// The second of the satellite store's writes does nothing
	fresh();
	ignore_write = 7u + 6400u + 2u;
	s = saved_job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_DIFFERS && s.diff_at == TWICE_AT + 3u && s.diff_want == 0x54u && s.diff_got == 0xD4u);
	stays_failed();
	// A byte in the same page changes during the single-byte writes
	fresh();
	flip_after = 3000;
	flip_at = SECTOR + 2u * 256u + 200u;
	s = saved_job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_DIFFERS && s.diff_at == 2u * 256u + 200u && s.diff_step == STEP_BYTES);
	CHECK((s.diff_want ^ s.diff_got) == 0x10u && s.writes == 3001u);
	stays_failed();
	// A byte in an unwritten page of the sector
	fresh();
	flip_after = 100;
	flip_at = SECTOR + 4000u;
	s = saved_job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_DIFFERS && s.diff_at == 4000u && s.diff_want == 0xFFu);
	stays_failed();
	// The sectors beside it
	for (int i = 0; i < 2; i++) {
		fresh();
		flip_after = 100;
		flip_at = i == 0 ? SECTOR - 1u : SECTOR + 4096u;
		s = saved_job(FRT_JOB_START);
		CHECK(s.result == FRT_RESULT_NEIGHBOR && s.holds == FRT_HOLDS_FAILED && s.round == 1u);
		stays_failed();
	}
	// During the day off: a bit of the pattern, then a bit of a neighbor
	for (int i = 0; i < 2; i++) {
		fresh();
		CHECK(saved_job(FRT_JOB_START).result == FRT_RESULT_WAITING);
		sim_flash_data[i == 0 ? SECTOR + 700u : SECTOR + 4097u] ^= 1u;
		restart();
		s = saved_job(FRT_JOB_CHECK);
		CHECK(s.result == (i == 0 ? FRT_RESULT_DIFFERS : FRT_RESULT_NEIGHBOR) && s.holds == FRT_HOLDS_FAILED);
		stays_failed();
	}
	// A sector that does not erase clean: no marker to put a fail mark on, and refused all the same
	fresh();
	sim_flash_bad_range(SECTOR, 4096u);
	s = saved_job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_ERROR);
	sim_flash_bad_range(0, 0);
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	CHECK(job(FRT_JOB_CLEAN).result == FRT_RESULT_CLEANED);
	CHECK(saved_job(FRT_JOB_START).result == FRT_RESULT_WAITING);
}

// Neither blank nor marked: everything but discard refuses, after a restart too
static void only_discard(void)
{
	restart();
	CHECK(holds() == FRT_HOLDS_OTHER);
	save();
	refused(FRT_JOB_START, FRT_REFUSED_CONTENT);
	refused(FRT_JOB_CHECK, FRT_REFUSED_CONTENT);
	refused(FRT_JOB_CLEAN, FRT_REFUSED_CONTENT);
	CHECK(job(FRT_JOB_DISCARD).result == FRT_RESULT_CLEANED && sector_blank());
	CHECK(saved_job(FRT_JOB_START).result == FRT_RESULT_WAITING);
}

static void cuts(void)
{
	// In the marker: one erase, then 5 of its 16 bytes
	fresh();
	save();
	sim_flash_cut_after(6);
	(void)job(FRT_JOB_START);
	CHECK(sim_flash_is_cut() && memcmp(sim_flash_data + SECTOR, "CRUCI\xFF", 6) == 0);
	only_discard();
	// In the erase of a finished run's pattern, cleaned after its pass or discarded while it waits. The simulator tears
	// the half this test leaves blank, so the tear is made here: bits on their way to 1 in the whole sector, the
	// marker among them or just spared
	for (int i = 0; i < 4; i++) {
		static uint8_t old[4096];
		fresh();
		CHECK(saved_job(FRT_JOB_START).result == FRT_RESULT_WAITING);
		restart();
		if (i < 2) {
			CHECK(saved_job(FRT_JOB_CHECK).result == FRT_RESULT_PASS);
		}
		save();
		sim_flash_cut_after(4);	// the record takes these four, so the erase is cut
		memcpy(old, sim_flash_data + SECTOR, sizeof(old));
		memset(old + AT_WAIT, 0, 4);
		(void)job(i < 2 ? FRT_JOB_CLEAN : FRT_JOB_DISCARD);
		CHECK(sim_flash_is_cut());
		for (uint32_t k = 0; k < sizeof(old); k++) {
			bool spared = i % 2 == 1 && k < sizeof(marker);
			sim_flash_data[SECTOR + k] = (uint8_t)(old[k] | (spared ? 0u : k * 37u));
		}
		if (i % 2 == 0) {
			only_discard();
			continue;
		}
		restart();
		CHECK(holds() == FRT_HOLDS_CUT_RUN);	// never waiting: a check would call the chip bad
		CHECK(saved_job(FRT_JOB_CLEAN).result == FRT_RESULT_CLEANED && sector_blank());
	}
	// In the middle of round 1: the next start sees its own marker, erases and runs from the beginning
	fresh();
	save();
	sim_flash_cut_after(3000);
	(void)job(FRT_JOB_START);
	CHECK(sim_flash_is_cut());
	restart();
	CHECK(holds() == FRT_HOLDS_CUT_RUN);
	save();
	refused(FRT_JOB_CHECK, FRT_REFUSED_CONTENT);
	flash_rewrite_status_t s = job(FRT_JOB_START);
	CHECK(s.result == FRT_RESULT_WAITING && s.erases == FLASH_REWRITE_ROUNDS + 1u);
	restart();
	CHECK(saved_job(FRT_JOB_CHECK).result == FRT_RESULT_PASS);
}

static void link(void)
{
	size_t n;
	fresh();
	const uint8_t status_req[1] = { DL_FLASH_REWRITE_OP_STATUS };
	CHECK(dl(status_req, 1, &n) == DL_ST_OK);
	CHECK(strstr((char *)reply + 1, "rewrite.chip=C84018\n") && strstr((char *)reply + 1, "rewrite.sector=0xFFE000\n"));
	CHECK(strstr((char *)reply + 1, "rewrite.holds=blank\n") && strstr((char *)reply + 1, "rewrite.saved=0\n"));
	static const uint8_t bad[][6] = {
		{ 0 }, { 1, DL_FLASH_REWRITE_OP_START }, { 2, DL_FLASH_REWRITE_OP_CHECK, 0 }, { 1, 6 }, { 1, 0xFF },
		{ 4, DL_FLASH_REWRITE_OP_READ, 0, 0, 1 },
		{ 5, DL_FLASH_REWRITE_OP_READ, 0, 0, 0, 0 }, { 5, DL_FLASH_REWRITE_OP_READ, 0, 0, 1, 1 },
		{ 5, DL_FLASH_REWRITE_OP_READ, 0, 0x10, 1, 0 }, { 5, DL_FLASH_REWRITE_OP_READ, 0xFF, 0x0F, 2, 0 },
		{ 5, DL_FLASH_REWRITE_OP_READ, 0xFF, 0xFF, 1, 0 },
	};
	for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); i++) {
		CHECK(dl(bad[i] + 1, bad[i][0], &n) == DL_ST_BAD_ARG && n == 1u);
	}
	CHECK(t.job == FRT_JOB_NONE);
	save();
	const uint8_t start[5] = { DL_FLASH_REWRITE_OP_START, 0x78, 0x56, 0x34, 0x12 };
	CHECK(dl(start, sizeof(start), &n) == DL_ST_OK);
	CHECK(dl(start, sizeof(start), &n) == DL_ST_BUSY);
	const uint8_t read[5] = { DL_FLASH_REWRITE_OP_READ, 0, 0, 0, 1 };
	CHECK(dl(read, sizeof(read), &n) == DL_ST_REFUSED);
	flash_rewrite_poll();
	CHECK(dl(status_req, 1, &n) == DL_ST_OK && strstr((char *)reply + 1, "rewrite.running=start\n"));
	CHECK(strstr((char *)reply + 1, "rewrite.holds=") == NULL);
	run();
	CHECK(dl(status_req, 1, &n) == DL_ST_OK && strstr((char *)reply + 1, "rewrite.holds=waiting\n"));
	CHECK(strstr((char *)reply + 1, "rewrite.written_at=305419896\n") && strstr((char *)reply + 1, "rewrite.result=waiting\n"));
	CHECK(n < 700u);	// room to DL_REPLY_MAX with every number at its longest
}
#else
// The power goes at every single unit (a programmed byte or an erase) of a start, a check and a clean. After each: the
// neighbors are untouched, the tool can always get back to a blank sector the stated way, and a second start passes
static void every_cut(void)
{
	uint32_t total = 0, n[FRT_HOLDS_COUNT] = { 0 };
	bool cut = true;
	fresh();
	for (uint32_t at = 1; cut; at++) {
		sim_flash_cut_after(0);
		memset(sim_flash_data + SECTOR - 4096u, 0xFF, 3u * 4096u);
		restart();
		save();
		sim_flash_cut_after(at);
		(void)job(FRT_JOB_START);
		cut = sim_flash_is_cut();
		if (!cut) {		// the start is over: the check and the clean
			memset(&t, 0, sizeof(t));
			save();
			(void)job(FRT_JOB_CHECK);
			cut = sim_flash_is_cut();
			if (!cut) {
				save();
				(void)job(FRT_JOB_CLEAN);
				cut = sim_flash_is_cut();
			}
		}
		if (!cut) {
			break;
		}
		total++;
		restart();
		flash_rewrite_holds_t h = holds();
		n[h]++;
		CHECK(h != FRT_HOLDS_UNREADABLE && h != FRT_HOLDS_FAILED);
		save();
		if (h == FRT_HOLDS_WAITING) {
			CHECK(job(FRT_JOB_CHECK).result == FRT_RESULT_PASS);
			h = holds();
			save();
		}
		if (h == FRT_HOLDS_PASSED) {
			CHECK(job(FRT_JOB_CLEAN).result == FRT_RESULT_CLEANED);
			save();
		} else if (h == FRT_HOLDS_OTHER) {
			CHECK(job(FRT_JOB_START).refused == FRT_REFUSED_CONTENT && job(FRT_JOB_DISCARD).result == FRT_RESULT_CLEANED);
			save();
		}
		CHECK(job(FRT_JOB_START).result == FRT_RESULT_WAITING);
		restart();
		CHECK(saved_job(FRT_JOB_CHECK).result == FRT_RESULT_PASS);
		CHECK(all_ff(sim_flash_data + SECTOR - 4096u, 4096u) && all_ff(sim_flash_data + SECTOR + 4096u, 4096u));
		if (failures != 0) {
			printf("cut after %u units\n", at);
			return;
		}
	}
	printf("%u cuts: %u blank, %u cut run, %u waiting, %u passed, %u other\n", total, n[FRT_HOLDS_BLANK],
	       n[FRT_HOLDS_CUT_RUN], n[FRT_HOLDS_WAITING], n[FRT_HOLDS_PASSED], n[FRT_HOLDS_OTHER]);
	CHECK(total > 1000u && n[FRT_HOLDS_CUT_RUN] != 0u && n[FRT_HOLDS_OTHER] != 0u);
}
#endif

int main(void)
{
#ifndef FLASH_REWRITE_CUTS
	good_chip();
	refusals();
	bad_chip();
	cuts();
	link();
#else
	every_cut();
#endif
	CHECK(outside == 0u && vendor == 0u && unlocked == 0u && locked == 0);
	sim_flash_free();
	printf("%s\n", failures ? "flash rewrite test FAILED" : "flash rewrite test passed");
	return failures ? 1 : 0;
}
