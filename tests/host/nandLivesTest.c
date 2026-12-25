// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Whole lives of a NAND region under drivers/flash/nand_sectors: many starts, most of them cut, in the start step or in
// a save. A page or block whose write or erase was cut is drawn again at EVERY later start, until its block is erased:
// old, new, half programmed or unreadable. nandPowerTest cuts each place of an operation; this one finds what takes
// several cuts in a row, with a page of an earlier cut changing its reading while a later start step is cut.
//
// After each start that isn't cut, every sector is compared: it holds what it held after the last settled start, or the
// save that was cut since. After a settled start it stays that way. Three saves in four rounds are cut, a life ends with
// three clean rounds, and then the region must take saves again.
//
// The layer is built with 64-byte pages (Makefile), so the radio's 32 blocks of 64 pages run in a reasonable time.
//   nandLivesTest                                                   the quick set (tools/ci.sh)
//   nandLivesTest lives <n> <seed> <blocks> <pages> <sectors> <bad> [life]    a new region, about 26 cuts in 40 starts
//   nandLivesTest radio <n> <seed> <filled> <bad> <hard|mild> [life]       32x64 with 608 sectors, used for a long time first
//   nandLivesTest lives-errors|radio-errors <worn> <n> ...          the same, and the chip reports errors too: reads,
//                                       programs, erases and bad-block marks go wrong, up to <worn> blocks wear out
//   nandLivesTest errors                                            single errors, each in the place that was once wrong
// Life 7919 of a seed is life 0 of the next one: seeds next to each other share lives.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flash/nand_sectors/nand_sectors.h"

#define PAGE		NAND_SECTORS_PAGE
#define SECTOR		NAND_SECTORS_SECTOR
#define RAW		(PAGE + 64u)
#define MAX_BLOCKS	32u
#define MAX_PAGES	(32u * 64u)
#define MAX_SECTORS	608u
#define ERASED		0xFFFFFFFFu

static int failures;
#define CHECK(cond) do { \
	if (!(cond)) { \
		printf("  FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
		failures++; \
	} \
} while (0)

// --- The NAND ---

typedef enum { SURE, CUT_PROGRAM, CUT_ERASE } weak_t;

typedef struct {
	uint8_t now[RAW];		// what this start reads
	uint8_t was[RAW], will[RAW];	// what the cut write or erase found, and what it was writing
	bool error, was_error;
	uint8_t weak;
} page_t;

static page_t nand[MAX_PAGES], nand_kept[MAX_PAGES];
static bool bad[MAX_BLOCKS], bad_kept[MAX_BLOCKS];
static uint32_t blocks, pages, sectors;
static bool off;			// the power is cut
static long cut_in;			// operations before the cut, below 0: none
static bool eager;			// the cut comes early at a seal, a first page or an erase
static bool in_save, last_free_used;
static uint32_t erases, cuts;
static void (*on_busy)(void);

// Errors the chip reports while the power stays on. script decides for a fixed test, one_in draws them for a life (one
// in so many, 0: none), and none come while the test itself reads
typedef enum { OP_READ, OP_PROGRAM, OP_ERASE, OP_BLOCK_BAD, OP_MARK_BAD, OPS } op_t;
typedef enum {
	WORKS,
	BUS_ERROR,	// NAND_ERROR or false: what was written or erased is in doubt, as after a cut
	CHIP_FAILED,	// NAND_FAILED: the same, and the block is worn out from now on
	WEAK,		// a program that reports success, reads back wrong now and either way at a later start
	POWER_CUT,
} fault_t;
static fault_t (*script)(op_t op, uint32_t at, const uint8_t *tag);
static uint32_t one_in[OPS], worn_max, worn_count, worn_at, errors;
static bool testing, worn[MAX_BLOCKS];
static uint32_t read_failed, fails_in_a_row;

static nand_sectors_t ns;
static uint16_t map[MAX_SECTORS];
static uint8_t live[MAX_BLOCKS], flags[MAX_BLOCKS];
static uint32_t order[MAX_BLOCKS];

static uint32_t rng;

static uint32_t rnd(uint32_t n)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng % n;
}

// How a page that was cut reads at this start
static void draw(page_t *p)
{
	uint32_t k;
	if (p->weak == CUT_ERASE) {
		k = rnd(4);
		if (k & 1u) {
			memset(p->now, 0xFF, RAW);
			p->error = false;
		} else {
			memcpy(p->now, p->was, RAW);
			p->error = p->was_error || (k == 2 && rnd(4) == 0);
		}
		return;
	}
	k = rnd(5);
	p->error = k == 2;
	memcpy(p->now, p->will, RAW);
	if (k == 0) {
		memset(p->now, 0xFF, RAW);
	} else if (k == 3) {
		memset(p->now + PAGE / 2, 0xFF, PAGE / 2);
	}
}

// The error of this operation. at: a page, or the block of an erase and a mark. A read fails at most twice in a row at
// one page: what fails for longer is a page that doesn't read
static fault_t fault(op_t op, uint32_t at, const uint8_t *tag)
{
	if (testing) {
		return WORKS;
	}
	fault_t f = WORKS;
	if (script != NULL) {
		f = script(op, at, tag);
	} else if (one_in[op] != 0) {
		uint32_t b = op == OP_PROGRAM ? at / pages : at;
		if (op == OP_ERASE && worn[b]) {
			f = CHIP_FAILED;
		} else if (rnd(one_in[op]) == 0) {
			f = op == OP_PROGRAM ? (rnd(2) ? WEAK : rnd(4) ? BUS_ERROR : CHIP_FAILED) :
			    op == OP_ERASE && rnd(4) == 0 ? CHIP_FAILED : BUS_ERROR;
		}
		if (f == CHIP_FAILED && !worn[b]) {
			// In the radio's region not two in the same few saves: that uses up every free block at once
			bool apart = pages <= 32 || worn_count == 0 || erases - worn_at >= 100;
			f = worn_count < worn_max && apart ? CHIP_FAILED : BUS_ERROR;
			if (f == CHIP_FAILED) {
				worn[b] = true;
				worn_count++;
				worn_at = erases;
			}
		}
		if (op == OP_READ || op == OP_BLOCK_BAD) {
			fails_in_a_row = f == WORKS ? 0 : read_failed == at ? fails_in_a_row + 1 : 1;
			read_failed = at;
			if (fails_in_a_row > 2) {
				f = WORKS;
				fails_in_a_row = 0;
			}
		}
	}
	errors += f != WORKS && f != POWER_CUT;
	return f;
}

typedef enum { AT_OTHER, AT_SEAL, AT_FIRST } place_t;

static bool cut_now(place_t at)
{
	if (cut_in < 0) {
		return false;
	}
	if (cut_in == 0) {
		return true;
	}
	cut_in--;
	return eager && ((at == AT_SEAL && rnd(3) == 0) || (at == AT_FIRST && rnd(5) == 0));
}

static bool dev_read(void *ctx, uint32_t page, uint16_t column, void *buf, uint32_t len)
{
	(void)ctx;
	if (off || page >= blocks * pages || fault(OP_READ, page, NULL) != WORKS || nand[page].error) {
		return false;
	}
	memcpy(buf, nand[page].now + column, len);
	return true;
}

static nand_result_t dev_program(void *ctx, uint32_t page, uint32_t src, const nand_chunk_t *chunks, unsigned n)
{
	(void)ctx;
	uint8_t t[RAW];
	if (off) {
		return NAND_ERROR;
	}
	if (src == NAND_SECTORS_NO_PAGE) {
		memset(t, 0xFF, RAW);
	} else {
		memcpy(t, nand[src].now, RAW);
	}
	for (unsigned i = 0; i < n; i++) {
		memcpy(t + chunks[i].column, chunks[i].data, chunks[i].len);
	}
	if (in_save && page % pages == 0) {
		nand_sectors_stats_t st;
		nand_sectors_get_stats(&ns, &st);
		last_free_used = last_free_used || st.blocks_free == 0;
	}
	const uint8_t *tag = t + PAGE + 8;
	bool seal = tag[4] == 0xFD && tag[5] == 0xFF;		// MARK_SEAL
	page_t *p = &nand[page];
	bool cut = cut_now(seal ? AT_SEAL : page % pages == 0 ? AT_FIRST : AT_OTHER);
	fault_t f = cut ? POWER_CUT : fault(OP_PROGRAM, page, tag);
	if (f != WORKS) {
		off = f == POWER_CUT;
		cuts += off;
		memcpy(p->was, p->now, RAW);
		memcpy(p->will, t, RAW);
		p->weak = CUT_PROGRAM;
		do {
			draw(p);
		} while (f == WEAK && !p->error && memcmp(p->now, t, RAW) == 0);
		return f == WEAK ? NAND_OK : f == CHIP_FAILED ? NAND_FAILED : NAND_ERROR;
	}
	memcpy(p->now, t, RAW);
	p->error = false;
	return NAND_OK;
}

static nand_result_t dev_erase(void *ctx, uint16_t block)
{
	(void)ctx;
	if (off) {
		return NAND_ERROR;
	}
	fault_t f = cut_now(AT_FIRST) ? POWER_CUT : fault(OP_ERASE, block, NULL);
	erases++;
	for (page_t *p = &nand[block * pages]; p < &nand[(block + 1u) * pages]; p++) {
		if (f != WORKS) {
			if (p->weak != SURE) {
				draw(p);
			}
			if (p->weak != CUT_ERASE) {
				memcpy(p->was, p->now, RAW);
				p->was_error = p->error;
			}
			p->weak = CUT_ERASE;
			draw(p);
		} else {
			memset(p->now, 0xFF, RAW);
			p->error = false;
			p->weak = SURE;
		}
	}
	off = f == POWER_CUT;
	cuts += off;
	return f == WORKS ? NAND_OK : f == CHIP_FAILED ? NAND_FAILED : NAND_ERROR;
}

static bool dev_block_bad(void *ctx, uint16_t block, bool *is_bad)
{
	(void)ctx;
	*is_bad = bad[block];
	return !off && fault(OP_BLOCK_BAD, block, NULL) == WORKS;
}

static void dev_mark_bad(void *ctx, uint16_t block)
{
	(void)ctx;
	bad[block] = bad[block] || fault(OP_MARK_BAD, block, NULL) == WORKS;
}

static void dev_busy(void *ctx)
{
	(void)ctx;
	if (on_busy != NULL) {
		on_busy();
	}
}

static nand_dev_t dev = {
	.spare_size = 64, .read = dev_read, .program = dev_program, .erase = dev_erase, .block_bad = dev_block_bad,
	.mark_bad = dev_mark_bad, .busy = dev_busy,
};

static void region(uint32_t b, uint32_t p, uint32_t s)
{
	blocks = b;
	pages = p;
	sectors = s;
	dev.blocks = (uint16_t)b;
	dev.pages_per_block = (uint16_t)p;
	memset(bad, 0, sizeof(bad));
	memset(worn, 0, sizeof(worn));
	worn_count = 0;
}

static void blank(void)
{
	for (uint32_t p = 0; p < blocks * pages; p++) {
		memset(nand[p].now, 0xFF, RAW);
		nand[p].error = false;
		nand[p].weak = SURE;
	}
}

// Power on, and a cut after so many programs and erases
static bool start(long cut)
{
	off = false;
	cut_in = cut;
	for (uint32_t p = 0; p < blocks * pages; p++) {
		if (nand[p].weak != SURE) {
			draw(&nand[p]);
		}
	}
	memset(&ns, 0, sizeof(ns));
	ns.dev = &dev;
	ns.sectors = (uint16_t)sectors;
	ns.map = map;
	ns.live = live;
	ns.flags = flags;
	ns.order = order;
	in_save = false;
	bool ok = nand_sectors_mount(&ns);
	in_save = true;
	return ok;
}

// --- The content: every sector is filled with one number ---

static uint32_t cur[MAX_SECTORS], alt[MAX_SECTORS];	// what a sector holds, and what a cut save was writing (or cur)
static uint32_t cur_kept[MAX_SECTORS], next_id;

static bool value(uint32_t s, uint32_t *v)
{
	uint32_t b[SECTOR / 4];
	testing = true;
	bool ok = nand_sectors_read(&ns, s * SECTOR, b, SECTOR);
	testing = false;
	if (!ok) {
		return false;
	}
	for (uint32_t i = 1; i < SECTOR / 4; i++) {
		if (b[i] != b[0]) {
			return false;
		}
	}
	*v = b[0];
	return true;
}

static bool save(uint32_t s, uint32_t v)
{
	uint32_t b[SECTOR / 4];
	for (uint32_t i = 0; i < SECTOR / 4; i++) {
		b[i] = v;
	}
	return v == ERASED ? nand_sectors_erase(&ns, s * SECTOR) : nand_sectors_replace(&ns, s * SECTOR, b);
}

// Sectors that hold neither. After a settled start what they read is what they have to hold from now on
static uint32_t wrong_sectors(void)
{
	uint32_t wrong = 0;
	bool settled = nand_sectors_settled(&ns);
	for (uint32_t s = 0; s < sectors; s++) {
		uint32_t v = 0;
		if (!value(s, &v) || (v != cur[s] && v != alt[s])) {
			wrong++;
		} else if (settled) {
			cur[s] = alt[s] = v;
		}
	}
	return wrong;
}

// Does the region take saves again? A start may meet a bad reading and leave it to the next
static bool saves_again(void)
{
	for (unsigned i = 0; i < 20; i++) {
		if (start(-1) && nand_sectors_settled(&ns)) {
			return true;
		}
	}
	return false;
}

typedef enum { FINE, LOST, REFUSED, STUCK } end_t;

static struct {
	uint32_t lives, lost, lost_sectors, refused, stuck, limit, saves, cuts, failed_saves, full;
} sum;

// Lives in which the chip reports errors too, about one in so many operations of each kind. Reads and the bad-block
// marks answer at the third try at the latest; up to so many blocks wear out in a life
static bool errors_on;

static void with_errors(uint32_t worn_blocks)
{
	errors_on = true;
	worn_max = worn_blocks;
	errors = 0;
	one_in[OP_READ] = 300;
	one_in[OP_PROGRAM] = pages > 32 ? 200 : 25;	// a block has to take a start step now and then
	one_in[OP_ERASE] = 6;
	one_in[OP_BLOCK_BAD] = 100;
	one_in[OP_MARK_BAD] = 4;
}

static void without_errors(void)
{
	errors_on = false;
	memset(one_in, 0, sizeof(one_in));
}

// A save that failed: old or new at the next start, but old if the layer says nothing is in doubt. After it the session
// goes on, and the layer has to refuse what it can't keep
static void refused_save(uint32_t s, uint32_t v, bool before)
{
	sum.failed_saves++;
	if (before && !nand_sectors_settled(&ns)) {
		alt[s] = v;
	}
}

// The end of a life. After chip errors: with the chip working again, the content holds and every sector can be saved,
// unless so many blocks wore out that the region has none left to turn over
static end_t ends_well(end_t end)
{
	if (end != FINE || !errors_on) {
		return end != FINE || saves_again() ? end : STUCK;
	}
	uint32_t kept[OPS], good = 0;
	memcpy(kept, one_in, sizeof(kept));
	memset(one_in, 0, sizeof(one_in));
	for (uint32_t b = 0; b < blocks; b++) {
		good += !bad[b] && !worn[b];
	}
	bool again = saves_again(), full = good * pages < (sectors + pages) * 2 + 2 * pages;
	uint32_t wrong = wrong_sectors();
	for (uint32_t i = 0; i < 12 && again && wrong == 0; i++) {
		uint32_t s = i % sectors;
		again = save(s, next_id);
		alt[s] = again || !nand_sectors_settled(&ns) ? next_id : alt[s];	// refused: old or new
		cur[s] = again ? next_id : cur[s];
		next_id++;
		again = start(-1) && nand_sectors_settled(&ns) && again;
		wrong = wrong_sectors();
	}
	memcpy(one_in, kept, sizeof(kept));
	sum.lost_sectors += wrong;
	sum.full += wrong == 0 && !again && full;
	return wrong != 0 ? LOST : again || full ? FINE : STUCK;
}

static void count(end_t e)
{
	sum.lives++;
	sum.lost += e == LOST;
	sum.refused += e == REFUSED;
	sum.stuck += e == STUCK;
}

static void print_errors(void)
{
	if (errors_on) {
		printf("    with %u chip errors, up to %u blocks worn: %u saves failed, %u lives ended without enough blocks\n",
		       (unsigned)errors, (unsigned)worn_max, (unsigned)sum.failed_saves, (unsigned)sum.full);
	}
}

// --- Lives of a small region, from its first save ---

static end_t small_life(uint32_t seed, uint32_t life, uint32_t bad_blocks)
{
	const unsigned rounds = 40;
	rng = ((seed * 7919u + life) * 2654435761u) | 1u;
	for (unsigned i = 0; i < 9; i++) {
		rnd(2);
	}
	memset(bad, 0, sizeof(bad));
	memset(worn, 0, sizeof(worn));
	worn_count = 0;
	for (uint32_t i = 0; i < bad_blocks; i++) {
		bad[rnd(blocks)] = true;
	}
	blank();
	for (uint32_t s = 0; s < sectors; s++) {
		cur[s] = alt[s] = ERASED;
	}
	next_id = 1;
	last_free_used = false;
	for (unsigned r = 0; r < rounds; r++) {
		bool clean = r + 3 >= rounds || rnd(4) == 0;
		eager = rnd(2) != 0;
		long cut = clean ? -1 : (long)rnd(rnd(2) ? 6 : rnd(2) ? 20 : 4 * pages);
		bool ok = start(cut);
		if (off) {
			continue;
		}
		uint32_t wrong = ok ? wrong_sectors() : sectors;
		if (wrong != 0) {
			sum.lost_sectors += last_free_used ? 0 : wrong;
			return LOST;
		}
		bool settled = nand_sectors_settled(&ns);
		if (settled && clean) {
			last_free_used = false;
		}
		for (uint32_t n = clean ? rnd(8) : 1 + rnd(12); n > 0; n--) {
			uint32_t s = rnd(2) ? rnd(sectors) : rnd(4);
			uint32_t v = rnd(5) == 0 ? ERASED : next_id++;
			if (v == cur[s]) {
				continue;
			}
			bool before = nand_sectors_settled(&ns), done = save(s, v);
			CHECK(before || !done);
			if (off) {
				CHECK(!done);
				alt[s] = v;
				break;
			}
			CHECK(!done || settled);
			if (!done) {
				if (errors_on) {
					refused_save(s, v, before);
					continue;
				}
				if (settled) {
					return REFUSED;
				}
				break;
			}
			cur[s] = alt[s] = v;
			sum.saves++;
		}
	}
	return ends_well(FINE);
}

// only: this life alone, or -1. A loss after a save took the last free block is counted apart (nand-sectors.md 7, known
// limits): with this few blocks, garbage collection can leave none
static void small_lives(uint32_t n, uint32_t seed, uint32_t b, uint32_t p, uint32_t s, uint32_t bad_blocks, long only)
{
	region(b, p, s);
	memset(&sum, 0, sizeof(sum));
	cuts = errors = 0;
	for (uint32_t i = only < 0 ? 0 : (uint32_t)only; i < n; i++) {
		end_t e = small_life(seed, i, bad_blocks);
		if (e == LOST && last_free_used) {
			sum.limit++;
			e = FINE;
		} else if (e != FINE && n > 1) {
			printf("    life %u: %s\n", (unsigned)i, e == LOST ? "lost" : e == STUCK ? "no saves" : "refused");
		}
		count(e);
		if (only >= 0) {
			break;
		}
	}
	printf("  %ux%u, %u sectors, %u bad, seed %u: %u lives, %u cuts, %u saves: %u lost, %u refused a save, %u take none"
	       " again (%u at the limit)\n", (unsigned)b, (unsigned)p, (unsigned)s, (unsigned)bad_blocks, (unsigned)seed,
	       (unsigned)sum.lives, (unsigned)cuts, (unsigned)sum.saves, (unsigned)sum.lost, (unsigned)sum.refused,
	       (unsigned)sum.stuck, (unsigned)sum.limit);
	print_errors();
}

// --- Lives of the radio's region, after long use ---

// Most settings are saved again and again, the rest now and then
static uint32_t pick(uint32_t filled)
{
	return rnd(2) ? rnd(filled) : rnd(12);
}

static void age(uint32_t filled, uint32_t bad_blocks)
{
	region(32, 64, MAX_SECTORS);
	blank();
	rng = filled * 77u + bad_blocks * 991u + 5u;
	while (bad_blocks > 0) {
		uint32_t b = rnd(blocks);
		bad_blocks -= !bad[b];
		bad[b] = true;
	}
	for (uint32_t s = 0; s < sectors; s++) {
		cur[s] = ERASED;
	}
	next_id = 1;
	CHECK(start(-1));
	for (uint32_t i = 0; i < filled + 4000u; i++) {
		uint32_t s = i < filled ? i : pick(filled);
		if (i > filled && i % 7 == 0) {
			start(-1);
		}
		if (save(s, next_id)) {
			cur[s] = next_id;
		}
		next_id++;
	}
	memcpy(nand_kept, nand, sizeof(nand));
	memcpy(bad_kept, bad, sizeof(bad));
	memcpy(cur_kept, cur, sizeof(cur));
}

static end_t radio_life(uint32_t filled, bool mild)
{
	unsigned rounds = mild ? 10 : 40, left = mild ? 1 + rnd(3) : rounds;
	bool in_a_row = rnd(2) != 0;
	end_t end = FINE;
	for (unsigned r = 0; r < rounds; r++) {
		bool clean = mild ? left == 0 || (!in_a_row && rnd(3) == 0) || r == 0 : r + 3 >= rounds || rnd(4) == 0;
		eager = rnd(2) != 0;
		uint32_t k = clean ? 0 : rnd(3);
		bool ok = start(clean ? -1 : (long)rnd(k == 0 ? 7 : k == 1 ? 30 : 4 * pages));
		if (off) {
			left -= left > 0;
			continue;
		}
		uint32_t wrong = ok ? wrong_sectors() : sectors;
		if (wrong != 0) {
			sum.lost_sectors += wrong;
			return LOST;
		}
		bool settled = nand_sectors_settled(&ns);
		for (uint32_t n = r == 0 && mild ? rnd(40) : clean ? 1 + rnd(8) : 1 + rnd(12); n > 0; n--) {
			uint32_t s = pick(filled), v = rnd(8) == 0 ? ERASED : next_id++;
			if (v == cur[s]) {
				continue;
			}
			bool before = nand_sectors_settled(&ns), done = save(s, v);
			CHECK(before || !done);
			if (off) {
				CHECK(!done);
				left -= left > 0;
				alt[s] = v;
				break;
			}
			CHECK(!done || settled);
			if (!done && errors_on) {
				refused_save(s, v, before);
				continue;
			}
			if (!done) {
				end = settled ? REFUSED : end;
				alt[s] = settled ? v : alt[s];
				break;
			}
			cur[s] = alt[s] = v;
			sum.saves++;
		}
	}
	return ends_well(end);
}

static void radio_lives(uint32_t n, uint32_t seed, uint32_t filled, uint32_t bad_blocks, bool mild, long only)
{
	uint32_t worn_blocks = worn_max;
	bool errors_then = errors_on;
	without_errors();
	age(filled, bad_blocks);
	if (errors_then) {
		with_errors(worn_blocks);
	}
	uint32_t id = next_id;
	memset(&sum, 0, sizeof(sum));
	cuts = errors = 0;
	for (uint32_t i = only < 0 ? 0 : (uint32_t)only; i < n; i++) {
		rng = ((seed * 7919u + i) * 2654435761u) | 1u;
		for (unsigned k = 0; k < 9; k++) {
			rnd(2);
		}
		memcpy(nand, nand_kept, sizeof(nand));
		memcpy(bad, bad_kept, sizeof(bad));
		memset(worn, 0, sizeof(worn));
		worn_count = 0;
		memcpy(cur, cur_kept, sizeof(cur));
		memcpy(alt, cur_kept, sizeof(alt));
		next_id = id;
		end_t e = radio_life(filled, mild);
		if (e != FINE && n > 1) {
			printf("    life %u: %s\n", (unsigned)i, e == LOST ? "lost" : e == STUCK ? "no saves" : "refused");
		}
		count(e);
		if (only >= 0) {
			break;
		}
	}
	printf("  32x64, %u of 608 sectors, %u bad, %s, seed %u: %u lives, %u cuts, %u saves: %u lost (%u sectors), %u refused a"
	       " save, %u take none again\n", (unsigned)filled, (unsigned)bad_blocks, mild ? "1 to 3 cuts" : "about 22 cuts",
	       (unsigned)seed, (unsigned)sum.lives, (unsigned)cuts, (unsigned)sum.saves, (unsigned)sum.lost,
	       (unsigned)sum.lost_sectors, (unsigned)sum.refused, (unsigned)sum.stuck);
	print_errors();
}

// --- The erases before the first save of a session ---

static uint32_t pause_erases, pauses, longest_run, second_at;
static bool second_done;

// What another task could do between two of them if nothing held it back: read, and save another sector. On a radio the
// board's lock serializes the layer's callers: a save, a read or an erase from another task waits until this save is
// done, and only tasks that don't use the flash run in the pauses. So this asks more of the layer than a radio does
static void other_task(void)
{
	uint32_t run = erases - pause_erases;
	pause_erases = erases;
	longest_run = run > longest_run ? run : longest_run;
	if (!ns.mounted || off) {
		return;
	}
	pauses++;
	void (*self)(void) = on_busy;
	on_busy = NULL;
	for (uint32_t s = 0; s < sectors; s++) {
		uint32_t v = 0;
		CHECK(value(s, &v) && (v == cur[s] || v == alt[s]));
	}
	if (pauses == second_at) {
		uint32_t s = 5;
		second_done = save(s, 5000);
		CHECK(second_done || off);
		alt[s] = 5000;
		if (second_done) {
			cur[s] = 5000;
		}
	}
	pause_erases = erases;		// the second save's own erases came with its pauses off
	on_busy = self;
}

static void pause_test(void)
{
	uint32_t most = 0, places = 0;
	longest_run = 0;
	for (second_at = 1; second_at < 24; second_at++) {
		for (long cut = -1; cut < 34; cut++) {
			region(24, 16, 40);
			blank();
			for (uint32_t s = 0; s < sectors; s++) {
				cur[s] = alt[s] = ERASED;
			}
			rng = 77u + second_at * 100u + (uint32_t)(cut + 1);
			eager = false;
			CHECK(start(-1));
			for (uint32_t s = 0; s < 12; s++) {
				CHECK(save(s, 100 + s));
				cur[s] = alt[s] = 100 + s;
			}
			CHECK(start(-1) && wrong_sectors() == 0);	// finishes the last save
			// The next session's first save, as on a new region: many blocks were never erased, or show nothing
			for (uint32_t p = 0; p < blocks * pages; p++) {
				nand[p].weak = nand[p].now[PAGE + 8] == 0xFF ? CUT_ERASE : SURE;
				memset(nand[p].was, 0xFF, RAW);
				nand[p].was_error = false;
			}
			CHECK(start(-1) && wrong_sectors() == 0);
			cut_in = cut;
			pauses = 0;
			second_done = false;
			pause_erases = erases;
			on_busy = other_task;
			alt[3] = 3000;
			bool done = save(3, 3000);
			on_busy = NULL;
			cut_in = -1;
			CHECK(done == !off);
			most = pauses > most ? pauses : most;
			places++;
			if (done) {
				cur[3] = 3000;
				CHECK(wrong_sectors() == 0);
				CHECK(save(5, 6000) && save(3, 6001));		// what waited for the lock
				cur[5] = alt[5] = 6000;
				cur[3] = alt[3] = 6001;
			}
			for (unsigned k = 0; k < 3; k++) {
				CHECK(start(-1) && nand_sectors_settled(&ns) && wrong_sectors() == 0);
			}
			CHECK(save(7, 7000));
			cur[7] = alt[7] = 7000;
			CHECK(start(-1) && wrong_sectors() == 0);
		}
	}
	CHECK(most > 10 && longest_run <= 1);
	printf("  a session's first save, another task reading and saving in its pauses: %u places, up to %u pauses, at most %u"
	       " erase between two\n", (unsigned)places, (unsigned)most, (unsigned)longest_run);
}

// --- One error the chip reports, and what a later start makes of it ---

// Settled, and sector s holds v
static bool holds(uint32_t s, uint32_t v)
{
	uint32_t got = 0;
	return nand_sectors_settled(&ns) && value(s, &got) && got == v;
}

// Every erase of one block goes wrong with this
static uint32_t script_block;
static fault_t script_with;
static fault_t erase_fails(op_t op, uint32_t at, const uint8_t *tag)
{
	(void)tag;
	return op == OP_ERASE && at == script_block ? script_with : WORKS;
}

// A full region with 10 bad blocks. The start block takes ten saves, and at the next start the last free block doesn't
// erase: the start block holds the only copy of those saves, so it must not give way
static void saves_in_start_block(void)
{
	for (unsigned k = 0; k < 2; k++) {
		region(32, 64, MAX_SECTORS);
		for (uint32_t b = 22; b < blocks; b++) {
			bad[b] = true;
		}
		blank();
		CHECK(start(-1));
		for (uint32_t s = 0; s < sectors; s++) {
			CHECK(save(s, 1000 + s));
		}
		for (uint32_t i = 0; i < 32; i++) {
			CHECK(save(i * 19 % sectors, 2000 + i));
		}
		CHECK(start(-1) && nand_sectors_settled(&ns));
		nand_sectors_stats_t st;
		nand_sectors_get_stats(&ns, &st);
		CHECK(st.blocks_free == 1 && ns.next + 20u <= pages);
		for (uint32_t s = 0; s < 10; s++) {
			CHECK(save(s, 90000 + s));
		}
		script_block = 0;
		while (live[script_block] != 0 || script_block == ns.open) {
			script_block++;
		}
		script_with = k == 0 ? CHIP_FAILED : BUS_ERROR;
		script = erase_fails;
		CHECK(start(-1));
		script = NULL;
		uint32_t wrong = 0;
		for (unsigned i = 0; i < 3; i++) {
			for (uint32_t s = 0; s < 10; s++) {
				uint32_t v = 0;
				wrong += !value(s, &v) || v != 90000 + s;
			}
			CHECK(start(-1));
		}
		printf("  the last free block doesn't erase (%s): %u of 10 saves lost\n", k == 0 ? "worn" : "error",
		       (unsigned)wrong / 3);
		CHECK(wrong == 0);
		// Without a free block nothing can be saved, and nothing is lost by it. Else the next save works
		CHECK(save(3, 777) == nand_sectors_settled(&ns));
		CHECK(k == 0 || holds(3, 777));
	}
}

// The first try of a save leaves a page that reads wrong now and right at the next start; the others don't work at all
static uint32_t weak_page;
static fault_t save_fails(op_t op, uint32_t at, const uint8_t *tag)
{
	if (op != OP_PROGRAM || (tag[4] | (tag[5] << 8)) != 100) {
		return WORKS;
	}
	if (weak_page != 0) {
		return BUS_ERROR;
	}
	if (at % 2 == 0) {
		return WORKS;		// the first page of the record
	}
	weak_page = at;
	return WEAK;
}

// erasing: the save erases the sector. collecting: the retry comes when garbage collection is due, not leveling
static void weak_save(bool erasing, bool collecting)
{
	region(32, 64, MAX_SECTORS);
	for (uint32_t b = 22; collecting && b < blocks; b++) {
		bad[b] = true;
	}
	blank();
	CHECK(start(-1));
	for (uint32_t s = 0; s < sectors; s++) {
		CHECK(s == 100 || save(s, 1000 + s));
	}
	CHECK(start(-1) && save(100, 5100));
	uint32_t old_block, victim, i = 0;
	nand_sectors_stats_t st;
	do {
		// The state the retry is to meet: a block with room, and the next new one brings a collection or leveling
		CHECK(save(200 + i * 7 % 400, 3000 + i));
		i++;
		old_block = map[100] / pages;
		nand_sectors_get_stats(&ns, &st);
		victim = ns.open == 0 ? 1 : 0;
		for (uint32_t b = 0; b < blocks; b++) {
			victim = b != ns.open && live[b] != 0 && (live[victim] == 0 || live[b] < live[victim]) ? b : victim;
		}
	} while (i < 5000 && (ns.open == old_block || ns.next < 2 || ns.next + 2u > pages ||
			      (collecting ? st.blocks_free > 2 || victim == old_block || live[victim] + 6u > pages : (uint16_t)(ns.opened - ns.leveled) < 16)));
	CHECK(i < 5000);
	uint32_t wanted = erasing ? ERASED : 777777;
	weak_page = 0;
	script = save_fails;
	CHECK(!save(100, wanted) && !nand_sectors_settled(&ns));
	script = NULL;
	CHECK(weak_page != 0 && !save(7, 1));
	page_t *weak = &nand[weak_page];
	weak->weak = SURE;			// read as this test says from here on
	memcpy(weak->now, weak->will, RAW);
	weak->error = false;
	CHECK(start(-1) && (holds(100, wanted) || holds(100, 5100)));
	uint32_t v = 0;
	CHECK(value(100, &v));
	// Other sectors are saved until the old record's block is used again. An erased sector reads the same without any
	// record, so for an erase the old one stays
	for (i = 0; !erasing && i < 6000 && nand[old_block * pages].now[PAGE + 8] != 0xFF; i++) {
		CHECK(save(i % 32 + 300, 60000 + i));
		if (map[100] / pages != old_block && live[old_block] == 0 && ns.open == old_block) {
			break;
		}
	}
	if (weak->now[PAGE + 8] != 0xFF && memcmp(weak->now, weak->will, RAW) == 0) {
		weak->error = true;
	}
	CHECK(start(-1));
	uint32_t after = 0;
	CHECK(value(100, &after));
	printf("  a failed %s, its retry with %s due: 0x%x at the next start, 0x%x later\n", erasing ? "erase" : "save",
	       collecting ? "a collection" : "leveling", (unsigned)v, (unsigned)after);
	CHECK(after == v && save(100, 8100) && start(-1) && holds(100, 8100));
}

// Cut start steps leave blocks that show nothing. One of them can't be erased at the next start, and shows its records
// again at the one after
static uint32_t script_left;
static fault_t erase_fails_for_a_while(op_t op, uint32_t at, const uint8_t *tag)
{
	(void)tag;
	return op == OP_ERASE && at == script_block && script_left > 0 && script_left-- > 0 ? BUS_ERROR : WORKS;
}

static uint32_t seals_left, cut_block;
static fault_t cut_at_seal(op_t op, uint32_t at, const uint8_t *tag)
{
	if (op != OP_PROGRAM || tag[4] != 0xFD || tag[5] != 0xFF || seals_left-- != 0) {
		return WORKS;
	}
	cut_block = at / pages;
	return POWER_CUT;
}

static void hidden_block(uint32_t times)
{
	region(8, 16, 40);
	blank();
	CHECK(start(-1) && save(0, 1111) && start(-1) && save(0, 2222));
	page_t first = nand[0];
	uint32_t hidden[3];
	for (unsigned i = 0; i < 3; i++) {
		seals_left = i < 2 ? 1 : 0;
		script = cut_at_seal;
		start(-1);
		script = NULL;
		CHECK(off);
		for (uint32_t p = 0; p < blocks * pages; p++) {
			if (nand[p].weak == CUT_PROGRAM) {
				memset(nand[p].now, 0xFF, RAW);		// the seal that was cut
				nand[p].error = false;
			}
			nand[p].weak = SURE;
		}
		hidden[i] = cut_block;
	}
	first = nand[cut_block * pages];
	CHECK(hidden[1] == 3 && hidden[2] == 4);
	for (unsigned i = 1; i < 3; i++) {
		memset(nand[hidden[i] * pages].now, 0xFF, RAW);		// as an erase that was cut may leave it
	}
	script_block = cut_block;
	script_left = times;
	script = erase_fails_for_a_while;
	CHECK(start(-1));
	bool settled = nand_sectors_settled(&ns);
	bool saved = save(0, 9999);
	script = NULL;
	CHECK(saved == settled);
	page_t *p = &nand[cut_block * pages];
	if (p[1].now[PAGE + 8] != 0xFF) {
		*p = first;
		p->error = true;
	}
	bool ok = start(-1);
	uint32_t v = 0;
	CHECK(value(0, &v));
	printf("  a hidden block that fails to erase %u times: the save is %s, the next start reads %u\n", (unsigned)times,
	       saved ? "taken" : "refused", (unsigned)v);
	CHECK(ok && v == (saved ? 9999 : 2222) && holds(0, v));
	CHECK(save(0, 4444) && start(-1) && holds(0, 4444));
}

static fault_t no_answer(op_t op, uint32_t at, const uint8_t *tag)
{
	(void)tag;
	return op == OP_BLOCK_BAD && at == script_block ? BUS_ERROR : WORKS;
}

// The block with the newest records doesn't say at one start whether it is bad. That start can only show the records in
// the other blocks: it must write nothing, or they would be sealed as the newest
static void silent_block(void)
{
	region(8, 16, 40);
	blank();
	CHECK(start(-1) && save(0, 1111) && start(-1) && save(0, 2222) && save(1, 3333));
	script_block = ns.open;
	script = no_answer;
	uint32_t before = erases;
	static page_t kept[8 * 16];
	memcpy(kept, nand, sizeof(kept));
	CHECK(start(-1) && !nand_sectors_settled(&ns) && !save(0, 4444) && !save(2, 4444));
	CHECK(erases == before && memcmp(kept, nand, sizeof(kept)) == 0);
	script = NULL;
	uint32_t v = 0;
	CHECK(start(-1) && nand_sectors_settled(&ns) && value(0, &v) && v == 2222 && holds(1, 3333));
	printf("  a block that doesn't answer at one start: the next one reads %u\n", (unsigned)v);
	CHECK(save(0, 4444) && start(-1) && holds(0, 4444) && holds(1, 3333));
}

// The power fails in the second seal of a start step. The next start reads both seals, so it is settled and what the
// start block replaces can be erased. That erase is cut too, the free blocks have worn out, and now the second seal
// doesn't read. The start block holds the only copy of the save, so it must not give way. The erase may also have left
// the save's first page, so that the source block looks as if the save had been cut in it: nothing on the chip tells the
// two apart
static void lone_seal(uint32_t pages_left)
{
	region(8, 16, 40);
	blank();
	CHECK(start(-1) && save(0, 1111) && save(0, 2222));
	uint32_t source = map[0] / pages, record = map[0];
	seals_left = 1;
	script = cut_at_seal;
	start(-1);
	script = NULL;
	CHECK(off && cut_block != source);
	page_t *seal = NULL;
	for (uint32_t p = 0; p < blocks * pages; p++) {
		if (nand[p].weak == CUT_PROGRAM) {
			seal = &nand[p];
		}
	}
	CHECK(seal != NULL);
	if (seal == NULL) {
		return;
	}
	seal->weak = SURE;
	seal->error = false;
	memcpy(seal->now, seal->will, RAW);
	CHECK(start(-1) && holds(0, 2222) && map[0] / pages == cut_block && live[source] == 0);
	memset(seal->now, 0xFF, RAW);
	for (uint32_t p = record + pages_left; p < record + 2; p++) {
		memset(nand[p].now, 0xFF, RAW);		// as an erase that was cut may leave it: the save before still shows
	}
	for (uint32_t b = 0; b < blocks; b++) {
		bad[b] = b != source && b != cut_block;
	}
	uint32_t v = 0;
	CHECK(start(-1) && value(0, &v));
	printf("  a start block with one seal left and no free block, %u of 2 pages left in its source: reads %u\n",
	       (unsigned)pages_left, (unsigned)v);
	CHECK(v == 2222 && save(1, 3333) == nand_sectors_settled(&ns));
	CHECK(start(-1) && value(0, &v) && v == 2222);
	memset(bad, 0, sizeof(bad));			// with a free block, saves work again
	CHECK(start(-1) && holds(0, 2222) && save(0, 4444) && start(-1) && holds(0, 4444));
}

static fault_t cut_at_second_page(op_t op, uint32_t at, const uint8_t *tag)
{
	(void)at;
	return op == OP_PROGRAM && tag[4] == 0 && tag[5] == 0 && tag[6] == 1 ? POWER_CUT : WORKS;
}

// The one page a cut program left, reading as it was to be from now on
static page_t *cut_page(void)
{
	for (uint32_t p = 0; p < blocks * pages; p++) {
		if (nand[p].weak == CUT_PROGRAM) {
			nand[p].weak = SURE;
			nand[p].error = false;
			memcpy(nand[p].now, nand[p].will, RAW);
			return &nand[p];
		}
	}
	return NULL;
}

// The other side of lone_seal. A save is cut in its second page, which reads right at the next start; that one is cut
// in its first seal, which reads right too, but the save's second page doesn't any more. No other block is free. This
// looks like the second case of lone_seal, so the start block stays and every save is refused. The cut save was never
// reported done, and the layer says that nothing is settled: it may read old again when the seal doesn't read any more.
// After a settled start it stays. nand-sectors.md 7 names this limit; the long set of nandPowerTest met it once
static void lone_seal_cut_save(void)
{
	region(8, 16, 40);
	blank();
	CHECK(start(-1) && save(0, 1111));
	uint32_t source = map[0] / pages;
	script = cut_at_second_page;
	save(0, 2222);
	page_t *half = cut_page();
	seals_left = 0;
	script = cut_at_seal;
	start(-1);
	script = NULL;
	page_t *seal = cut_page();
	CHECK(half != NULL && seal != NULL && cut_block != source);
	if (half == NULL || seal == NULL) {
		return;
	}
	memset(half->now, 0xFF, RAW);
	for (uint32_t b = 0; b < blocks; b++) {
		bad[b] = b != source && b != cut_block;
	}
	uint32_t v = 0, after = 0;
	CHECK(start(-1) && value(0, &v) && (v == 1111 || v == 2222));
	bool settled = nand_sectors_settled(&ns);
	CHECK(settled || (!save(0, 3333) && !save(0, v) && !save(1, 3333) && !save(39, ERASED)));
	CHECK(value(0, &after) && after == v);
	memset(seal->now, 0xFF, RAW);
	CHECK(start(-1) && value(0, &after) && (after == 1111 || after == 2222) && (after == v || !settled));
	printf("  a cut save in a start block with one seal: reads %u, %ssettled, then %u\n", (unsigned)v, settled ? "" : "not ",
	       (unsigned)after);
	memset(bad, 0, sizeof(bad));
	CHECK(start(-1) && nand_sectors_settled(&ns) && holds(0, after) && start(-1) && holds(0, after));
	CHECK(save(0, 4444) && start(-1) && holds(0, 4444));
}

static void error_tests(void)
{
	saves_in_start_block();
	lone_seal(0);
	lone_seal(1);
	lone_seal_cut_save();
	weak_save(false, false);
	weak_save(true, false);
	weak_save(false, true);
	weak_save(true, true);
	hidden_block(1);
	hidden_block(1000);
	silent_block();
}

// --- The quick set ---

// One life for each cause of a loss this layer had. All five lose a sector on 887f4d64a (make nandLivesTest-887f4d64a
// NAND_LIVES_AT=887f4d64a), and none of the other causes is at work in the first three and the last. In the fourth the
// loss is gone once a lone seal alone is judged as today. The lives after those were chosen the other way round: each
// loses a sector once the named step is taken out of the layer
static void fixed_lives(void)
{
	static const struct {
		const char *cause;
		uint32_t blocks, pages, sectors, bad, seed, life;
		bool errors;
	} fixed[] = {
		{ "the blocks a start gives up and the records it copies, decided apart", 8, 8, 6, 0, 1, 8400, false },
		{ "a sequence number given out twice", 10, 8, 10, 1, 1, 180, false },
		{ "a start block without its START page taken for another", 6, 8, 6, 0, 3, 3468, false },
		{ "a seal left in a block whose erase was cut", 10, 8, 10, 1, 4, 2379, false },
		{ "the newest block gives way for a seal read once", 10, 8, 10, 1, 16, 13473, false },
		{ "blocks that show nothing are erased before the start step", 10, 8, 10, 1, 1, 2143, false },
		{ "one seal counts only with whole pages before it", 8, 8, 6, 0, 1, 3017, true },
		{ "one seal counts only with whole pages before it", 8, 8, 10, 0, 102, 3123, true },
		{ "a start block that was replaced has no say", 8, 8, 10, 0, 102, 1450, true },
		{ "a start block that was replaced has no say", 10, 8, 10, 1, 1, 1110, true },
		{ "the second try of a save leaves the first one open", 8, 8, 6, 0, 1, 123, true },
		{ "the second try of a save leaves the first one open", 8, 8, 10, 0, 102, 632, true },
		{ "the first try's block stays until the save is done", 8, 8, 10, 0, 102, 3776, true },
	};
	for (unsigned i = 0; i < sizeof(fixed) / sizeof(fixed[0]); i++) {
		region(fixed[i].blocks, fixed[i].pages, fixed[i].sectors);
		if (fixed[i].errors) {
			with_errors(0);
		}
		end_t e = small_life(fixed[i].seed, fixed[i].life, fixed[i].bad);
		without_errors();
		printf("  %s, %ux%u, life %u: %s\n", fixed[i].cause, (unsigned)blocks, (unsigned)pages, (unsigned)fixed[i].life,
		       e == FINE ? "fine" : e == LOST ? "LOST" : "SAVES REFUSED");
		CHECK(e == FINE);
	}
}

static void no_loss(void)
{
	CHECK(sum.lost == 0 && sum.refused == 0 && sum.stuck == 0);
}

// With chip errors the known limit (nand-sectors.md 7) is met more often: a start without a free block. With give_way
// taken out, none of the sets lost anything, but more of the regions took no save again. With blocks that wear out, the
// last free ones can go too
static void small_with_errors(void)
{
	CHECK(sum.refused == 0 && sum.lost + sum.limit <= sum.lives / 250u &&
	      sum.stuck <= (worn_max != 0 ? sum.lives / 250u : 0));
}

int main(int argc, char **argv)
{
	uint32_t a[9] = { 0 };
	for (int i = 2; i < argc && i < 11; i++) {
		a[i - 2] = (uint32_t)strtoul(argv[i], NULL, 10);
	}
	// "lives-errors <worn>" and "radio-errors <worn>": the same with chip errors; <worn> comes before the other arguments
	if (argc >= 8 && strstr(argv[1], "-errors") != NULL) {
		with_errors(a[0]);
		memmove(a, a + 1, sizeof(a) - sizeof(a[0]));
		*strchr(argv[1], '-') = 0;
		argv[2] = argv[1];
		argv++;
		argc--;
	}
	if (argc >= 8 && strcmp(argv[1], "lives") == 0) {
		small_lives(a[0], a[1], a[2], a[3], a[4], a[5], argc > 8 ? (long)a[6] : -1);
		// Small blocks: a few start steps cut in a row use up the free ones, and one gives way (nand-sectors.md 7,
		// known limits). Every loss found so far was that: with give_way taken out, the same sets lost none
		if (!errors_on) {
			CHECK(sum.refused == 0 && sum.stuck == 0 && sum.lost <= (a[3] <= 16 ? a[0] / 1000u : 0));
		} else {
			small_with_errors();
		}
	} else if (argc >= 7 && strcmp(argv[1], "radio") == 0) {
		radio_lives(a[0], a[1], a[2], a[3], strcmp(argv[6], "mild") == 0, argc > 7 ? (long)a[5] : -1);
		if (worn_max == 0 || !errors_on) {
			no_loss();
		} else {
			// Blocks that wear out one after another between two saves can use up the free ones: the same limit
			CHECK(sum.refused == 0 && sum.lost <= sum.lives / 300u && sum.stuck <= sum.lives / 50u);
		}
	} else if (argc == 2 && strcmp(argv[1], "errors") == 0) {
		error_tests();
	} else if (argc == 1) {
		error_tests();
		fixed_lives();
		pause_test();
		small_lives(1500, 2, 8, 8, 6, 0, -1);
		no_loss();
		small_lives(1500, 2, 10, 8, 10, 1, -1);
		no_loss();
		small_lives(1500, 2, 8, 16, 20, 0, -1);
		no_loss();
		small_lives(1000, 2, 10, 16, 40, 0, -1);
		no_loss();
		radio_lives(60, 2, 300, 4, false, -1);
		no_loss();
		radio_lives(60, 2, MAX_SECTORS, 10, false, -1);
		no_loss();
		radio_lives(100, 2, MAX_SECTORS, 0, true, -1);
		no_loss();
		with_errors(0);
		small_lives(1000, 2, 8, 8, 6, 0, -1);
		no_loss();
		small_lives(1000, 2, 8, 16, 20, 0, -1);
		no_loss();
		radio_lives(40, 2, MAX_SECTORS, 0, false, -1);
		no_loss();
		radio_lives(40, 2, MAX_SECTORS, 10, false, -1);
		no_loss();
		with_errors(1);
		small_lives(1000, 2, 10, 16, 30, 1, -1);
		small_with_errors();
		radio_lives(60, 2, MAX_SECTORS, 4, true, -1);
		no_loss();
		without_errors();
	} else {
		printf("usage: see the top of nandLivesTest.c\n");
		return 2;
	}
	printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
	return failures != 0;
}
