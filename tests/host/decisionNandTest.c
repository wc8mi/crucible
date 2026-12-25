// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/storage/decision_record.c on drivers/flash/nand_sectors over a simulated NAND, with cuts at every kind of page
// program and block erase (docs/spec/decision-record.md 7). decisionModelTest covers the record's own rules. This shows
// that the layer below fits them.
//
//   decisionNandTest <lives> <seed> [open]
//
// Without open a torn page keeps what it showed first. With open it may show other content at each start, as a real one
// can. The layer has to hide that, and the one in this tree does not: with open this FAILS today, so make run leaves it
// out (make decision-record-nand-open). It must pass before any NAND radio uses the record. To try another copy of the
// layer: make -B decision-record-nand-open DRLAYER=<dir>, with the copy in <dir>/flash/nand_sectors/. One that has
// nand_sectors_settled is asked (-DLAYER_SETTLES, set by the Makefile).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "flash/nand_sectors/nand_sectors.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

#define BLOCKS	8u
#define PPB	8u
#define PAGES	(BLOCKS * PPB)
#define RAW	(NAND_SECTORS_PAGE + 64u)
#define SECTORS	6u			// the record is in 1 and 2. The others are written too, so that blocks are reclaimed
#define BASE	STORAGE_SECTOR

static struct {
	uint8_t data[RAW], full[RAW];	// full: what a program that was cut was to write
	bool error, torn;		// error: reads fail. torn: open to another draw at each start
} page[PAGES];
static bool off, open_pages;
static long cut_in;			// operations until the cut, below 0: none

static uint32_t rng;
static uint32_t rnd(uint32_t n)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng % n;
}

static void draw(unsigned p)		// a torn page: blank, all of it, unreadable, or without the end of its data
{
	unsigned k = rnd(4);

	memcpy(page[p].data, page[p].full, RAW);
	page[p].error = k == 2;
	if (k == 0) {
		memset(page[p].data, 0xFF, RAW);
	} else if (k == 3) {
		memset(page[p].data + NAND_SECTORS_PAGE / 2u, 0xFF, NAND_SECTORS_PAGE / 2u);
	}
}

static bool cut_now(void)
{
	return cut_in >= 0 && cut_in-- == 0;
}

static bool page_read(void *ctx, uint32_t p, uint16_t column, void *buf, uint32_t len)
{
	(void)ctx;
	if (off || page[p].error) {
		return false;
	}
	memcpy(buf, page[p].data + column, len);
	return true;
}

static nand_result_t page_program(void *ctx, uint32_t p, uint32_t src, const nand_chunk_t *chunks, unsigned n)
{
	(void)ctx;
	if (off) {
		return NAND_ERROR;
	}
	if (src == NAND_SECTORS_NO_PAGE) {
		memset(page[p].full, 0xFF, RAW);
	} else {
		memmove(page[p].full, page[src].data, RAW);
	}
	for (unsigned i = 0; i < n; i++) {
		memcpy(page[p].full + chunks[i].column, chunks[i].data, chunks[i].len);
	}
	if (cut_now()) {
		off = page[p].torn = true;
		draw(p);
		return NAND_ERROR;
	}
	memcpy(page[p].data, page[p].full, RAW);
	return NAND_OK;
}

static nand_result_t block_erase(void *ctx, uint16_t block)
{
	(void)ctx;
	if (off) {
		return NAND_ERROR;
	}
	off = cut_now();
	for (unsigned p = block * PPB; p < (block + 1u) * PPB; p++) {
		if (!off || rnd(2) != 0) {
			memset(page[p].data, 0xFF, RAW);
			page[p].error = page[p].torn = false;
		}
	}
	return off ? NAND_ERROR : NAND_OK;
}

static bool block_bad(void *ctx, uint16_t block, bool *is_bad)
{
	(void)ctx;
	(void)block;
	*is_bad = false;
	return !off;
}

static void mark_bad(void *ctx, uint16_t block)
{
	(void)ctx;
	(void)block;
}

static const nand_dev_t dev = { .pages_per_block = PPB, .blocks = BLOCKS, .spare_size = 64, .read = page_read,
				.program = page_program, .erase = block_erase, .block_bad = block_bad, .mark_bad = mark_bad };
static uint16_t ns_map[SECTORS];
static uint8_t ns_live[BLOCKS], ns_flags[BLOCKS];
static uint32_t ns_order[BLOCKS];
static nand_sectors_t ns;

static int unread = -1;			// a sector whose reads fail, -1: none

static bool flash_read(uint32_t a, void *buf, uint32_t n)
{
	return !off && unread != (int)(a / STORAGE_SECTOR) && nand_sectors_read(&ns, a, buf, n);
}
static bool flash_write(uint32_t a, const void *buf, uint32_t n) { return nand_sectors_write(&ns, a, buf, n) && !off; }
static bool flash_erase(uint32_t a) { return nand_sectors_erase(&ns, a) && !off; }
static bool flash_replace(uint32_t a, const void *buf) { return nand_sectors_replace(&ns, a, buf) && !off; }
#ifdef LAYER_SETTLES
static bool flash_settled(void) { return nand_sectors_settled(&ns); }
#else
static bool flash_settled(void) { return true; }	// it can't tell. True for pages that stay as they are, so without open
#endif
static hal_flash_t flash = { .erase_size = STORAGE_SECTOR, .size = SECTORS * STORAGE_SECTOR, .read = flash_read,
			     .write = flash_write, .erase = flash_erase, .replace = flash_replace,
			     .settled = flash_settled };
const board_t board = { .flash = &flash };

static uint8_t buffer[STORAGE_SECTOR];
uint8_t *storage_buffer_acquire(void) { return buffer; }
void storage_buffer_release(void) {}
void storage_lock(void) {}
void storage_unlock(void) {}
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len) { return ~nand_sectors_crc(~crc, buf, len); }

// --- One life ---

static unsigned long starts, cuts, syncs;

// Start the layer. False: it doesn't mount without a cut
static bool power_on(long cut)
{
	off = false;
	cut_in = cut;
	starts++;
	for (unsigned p = 0; open_pages && p < PAGES; p++) {
		if (page[p].torn) {
			draw(p);
		}
	}
	memset(&ns, 0, sizeof(ns));
	ns.dev = &dev;
	ns.sectors = SECTORS;
	ns.map = ns_map;
	ns.live = ns_live;
	ns.flags = ns_flags;
	ns.order = ns_order;
	return nand_sectors_mount(&ns) || off;
}

static void blank_chip(void)
{
	memset(page, 0, sizeof(page));
	for (unsigned p = 0; p < PAGES; p++) {
		memset(page[p].data, 0xFF, RAW);
	}
}

static const char *one_life(void)
{
	uint8_t id[DECISION_ID_LEN] = { 7 }, answer = 0, before = 0, last = 0;	// 0: no answer yet
	decision_t d;

	blank_chip();
	for (unsigned round = 0; round < 40; round++) {
		bool clean = round >= 36 || rnd(4) == 0;
		if (!power_on(clean ? -1 : (long)rnd(rnd(2) ? 6 : 30))) {
			return "the layer does not start";
		}
		if (!off) {
			decision_start(&d, BASE);
		}
		if (off) {
			cuts++;
			continue;
		}
		uint8_t is = d.state == DECISION_MADE ? d.answer : 0;
		if (d.state == DECISION_UNKNOWN || d.state == DECISION_NEWER) {
			return "cannot tell after cuts alone";
		}
		if (is != answer && is != before) {
			return "a wrong answer";
		}
		answer = before = is;			// this start said it: no later one may say anything else
		for (unsigned n = rnd(4); n > 0; n--) {	// other users of the layer
			uint8_t b[64];
			uint32_t a = (rnd(2) ? 0 : 3u + rnd(SECTORS - 3u)) * STORAGE_SECTOR;
			memset(b, (int)rnd(256), sizeof(b));
			if (flash_erase(a)) {
				flash_write(a + rnd(60) * 64u, b, sizeof(b));
			}
		}
		if (!decision_prepare(&d)) {
			cuts += off;
			if (!off) {
				return "a sync is refused";
			}
			continue;
		}
		last = (uint8_t)(last % 250u + 1u);
		if (decision_write(&d, last, id)) {
			answer = before = last;
			syncs++;
		} else if (off) {
			cuts++;
			answer = last;			// or before
		} else {
			return "a write fails";
		}
	}
	return NULL;
}

// A start without a cut. What it says, 0: "cannot tell". bad: this sector can't be read, only now
static uint8_t say(decision_t *d, int bad)
{
	if (!power_on(-1)) {
		return 255;
	}
	unread = bad;
	decision_start(d, BASE);
	unread = -1;
	return d->state == DECISION_MADE ? d->answer : 0;
}

static bool sync_cut(decision_t *d, uint8_t answer, long cut)		// cut: operations of the chip until it, -1: none
{
	static const uint8_t id[DECISION_ID_LEN] = { 7 };
	cut_in = cut;
	return decision_prepare(d) && decision_write(d, answer, id);
}

// Recoveries cut at one operation until the list of the sector that answers is full (its last entry that counts is then
// an answer or "cannot tell"), then a cut in the replace that starts the list again. Every start after that must say the
// same, and every start after the next sync too
static const char *full_list(long at, long last_cut, unsigned *kinds)
{
	decision_t d;
	uint8_t end[128];
	bool full = false;

	blank_chip();
	say(&d, -1);
	if (!sync_cut(&d, 1, -1)) {			// in the second sector of the record
		return "a sync without a cut does not work";
	}
	for (unsigned i = 0; !full && i < 80; i++) {
		say(&d, BASE / STORAGE_SECTOR);
		sync_cut(&d, 2, at);
		say(&d, -1);
		if (!flash_read(BASE + 2u * STORAGE_SECTOR - sizeof(end), end, sizeof(end))) {
			return "the list can't be read";
		}
		full = end[0] == 'C';
	}
	uint8_t was = say(&d, -1);
	if (!full || was > 1) {
		return NULL;				// this cut comes after the sync, or in the other sector
	}
	*kinds |= 1u << was;
	say(&d, BASE / STORAGE_SECTOR);
	if (sync_cut(&d, 2, last_cut) || !off) {
		return "the replace is not cut";
	}
	uint8_t r = say(&d, -1);
	if (r != was && r != 0) {
		return "a wrong answer after the cut replace";
	}
	for (unsigned i = 0; i < 12; i++) {
		if (say(&d, -1) != r) {
			return "the result changes after the cut replace";
		}
	}
	if (!sync_cut(&d, 3, -1)) {
		return "a sync without a cut does not work";
	}
	for (unsigned i = 0; i < 12; i++) {
		if (say(&d, -1) != 3) {
			return "the result changes after the next sync";
		}
	}
	return NULL;
}

int main(int argc, char **argv)
{
	unsigned long lives = argc > 1 ? strtoul(argv[1], NULL, 0) : 300, failed = 0;

	rng = 1u + 7919u * (uint32_t)(argc > 2 ? strtoul(argv[2], NULL, 0) : 1);
	open_pages = argc > 3 && strcmp(argv[3], "open") == 0;
	for (unsigned long n = 0; n < lives; n++) {
		const char *why = one_life();
		if (why != NULL && failed++ < 5) {
			printf("FAIL life %lu, start %lu: %s\n", n, starts, why);
		}
	}
	unsigned kinds = 0;
	for (long at = 0; at < 18; at++) {
		for (long k = 0; k < 2 * 4; k++) {		// the two pages of the replace, each torn in several ways
			const char *why = full_list(at, k & 1, &kinds);
			if (why != NULL && failed++ < 10) {
				printf("FAIL full list, cut %ld, then %ld: %s\n", at, k & 1, why);
			}
		}
	}
	if (kinds != 3) {
		printf("FAIL full list: never full with an answer and with \"cannot tell\"\n");
		failed++;
	}
	printf("decisionNandTest: %lu lives%s, %lu starts, %lu cuts, %lu syncs, %lu failed\n", lives,
	       open_pages ? " with open pages" : "", starts, cuts, syncs, failed);
	return failed != 0;
}
