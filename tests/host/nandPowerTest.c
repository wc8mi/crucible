// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Power cuts in drivers/flash/nand_sectors on a NAND whose cut pages stay weak (docs/spec/nand-sectors.md 7).
//
// The fault model: a cut write changes only the page being written. Until that page's block is erased it reads as the
// old state, the new state, a mix or an error, drawn again at every start. A cut erase leaves any of these in each page
// of its block, drawn again at every start too. Everything else stays. A page never passes its CRC by chance. A mix is
// the new tag with half the data, or the data without the tag; a block's first page is not drawn as the second kind,
// because the layer refuses a region with such a block as someone else's data and touches nothing (section 4).
//
// One run: an operation is cut, then any number of starts are cut, then a start finishes. Its content must be the old or
// the new one, with all that was reported saved in it. Two more starts, a save, two more starts, enough saves to reuse
// every spare block and two more starts follow, each compared whole. Every save must work.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nandLayer.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static uint32_t rng;
static uint32_t rnd(void)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng;
}

// --- The simulated NAND ---

#define PAGE		NAND_SECTORS_PAGE
#define SPARE		64u
#define RAW		(PAGE + SPARE)
#define SECTOR		NAND_SECTORS_SECTOR
#define MAX_BLOCKS	32u
#define MAX_PPB		64u
#define MAX_PAGES	(MAX_BLOCKS * MAX_PPB)
#define MAX_SECTORS	640u
#define MAX_WEAK	512u

typedef enum { AS_OLD, AS_NEW, AS_TAG, AS_DATA, AS_ERROR, DRAWS } draw_t;

typedef struct {
	uint32_t page, cut;		// cut: which power cut made it weak
	uint8_t was[RAW], will[RAW];	// the page before the cut operation, and as it would have left it
	bool was_err, will_err;
} weak_t;

typedef struct {
	uint8_t data[MAX_PAGES][RAW];
	bool err[MAX_PAGES];		// reads fail
	uint16_t next[MAX_BLOCKS];	// the next page to program, ppb: erase it first
	bool dirty[MAX_BLOCKS];		// changed since the snapshot
} flash_t;

static flash_t nand, kept;
static weak_t weak[MAX_WEAK];
static unsigned weaks;
static uint32_t ops, cut_at, cuts, programs, erases, violations;
static bool stuck;		// the chip takes no program and no erase, without a failure of its own
static bool off, worn_program[MAX_BLOCKS], worn_erase[MAX_BLOCKS];
static uint32_t bad_marks;
// A fault without a power cut, from program number fault_at on: the next fault_pages pages (with fault_half only second
// halves of a record) read back wrong now and may read right at a later start, or the next fault_blocks blocks wear out
static uint32_t fault_at, fault_pages, fault_blocks;
static bool fault_half;
static bool saving, tight;	// tight: a run at the known limit (last_block, last_seal)
static uint32_t last_opened;	// how often a save opened the last free block

static nand_dev_t dev;
static uint16_t sectors;
static const nand_layer_t *layer = &layer_tree;

static uint32_t ppb(void) { return dev.pages_per_block; }

// The known limit (nand-sectors.md 7), in a save: its garbage collection copied into the last free block. If the power
// fails before the next start has a block of its own, two more cuts at the wrong places can lose what was copied
static void last_block(uint32_t page)
{
	nand_sectors_stats_t st;
	if (saving && page % ppb() == 0) {
		layer->stats(&st);
		tight = tight || st.blocks_free == 0;
		last_opened += st.blocks_free == 0;
	}
}

// The number in the tag of the last seal of block b that no cut touched, 0 for none
static uint32_t sure_seal(uint16_t b)
{
	uint32_t found = 0;
	for (uint32_t p = b * ppb(); p < (b + 1u) * ppb(); p++) {
		const uint8_t *tag = &nand.data[p][PAGE + 8u];
		bool sure = !nand.err[p] && tag[4] == 0xFD && tag[5] == 0xFF && tag[7] == 0xE5;
		for (unsigned i = 0; i < weaks && sure; i++) {
			sure = weak[i].page != p;
		}
		if (sure) {
			memcpy(&found, tag, 4);
		}
	}
	return found;
}

// The same limit in a start: no other block is free, so it erases a sealed start block for the ones that replaced it,
// and every seal those show is from a write that was cut
static void last_seal(uint16_t b)
{
	nand_sectors_stats_t st;
	uint32_t mine = saving ? 0 : sure_seal(b);
	if (mine == 0) {
		return;
	}
	for (uint16_t i = 0; i < dev.blocks; i++) {
		if (sure_seal(i) > mine) {
			return;
		}
	}
	layer->stats(&st);
	tight = tight || st.blocks_free <= 1;
}

static bool begin(bool *torn)
{
	*torn = false;
	if (off) {
		return false;
	}
	if (++ops == cut_at) {
		off = *torn = true;
		cuts++;
	}
	return true;
}

static weak_t *weaken(uint32_t page)
{
	CHECK(weaks < MAX_WEAK);
	weak_t *w = &weak[weaks < MAX_WEAK ? weaks++ : 0];
	w->page = page;
	w->cut = cuts;
	memcpy(w->was, nand.data[page], RAW);
	w->was_err = nand.err[page];
	w->will_err = false;
	return w;
}

static void strengthen(uint32_t first, uint32_t n)
{
	unsigned k = 0;
	for (unsigned i = 0; i < weaks; i++) {
		if (weak[i].page < first || weak[i].page >= first + n) {
			if (k != i) {
				weak[k] = weak[i];
			}
			k++;
		}
	}
	weaks = k;
}

static bool sim_read(void *ctx, uint32_t page, uint16_t column, void *buf, uint32_t len)
{
	if (off || page >= dev.blocks * ppb() || column + len > RAW || nand.err[page]) {
		return false;
	}
	memcpy(buf, &nand.data[page][column], len);
	return true;
}

static nand_result_t sim_program(void *ctx, uint32_t page, uint32_t src, const nand_chunk_t *c, unsigned n)
{
	static uint8_t buf[RAW];
	bool torn;
	uint32_t b = page / ppb();
	if (page >= dev.blocks * ppb() || (src != NAND_SECTORS_NO_PAGE && nand.err[src]) || stuck ||
	    !begin(&torn)) {
		return NAND_ERROR;
	}
	if (src != NAND_SECTORS_NO_PAGE) {
		memcpy(buf, nand.data[src], RAW);
	} else {
		memset(buf, 0xFF, RAW);
	}
	for (unsigned i = 0; i < n; i++) {
		memcpy(&buf[c[i].column], c[i].data, c[i].len);
	}
	programs++;
	last_block(page);
	violations += page % ppb() != nand.next[b];
	nand.next[b] = (uint16_t)(page % ppb() + 1u);
	nand.dirty[b] = true;
	if (torn) {
		memcpy(weaken(page)->will, buf, RAW);
		return NAND_ERROR;
	}
	if (fault_pages != 0 && programs >= fault_at && !(fault_half && page % 2 == 0)) {
		fault_pages--;
		memcpy(weaken(page)->will, buf, RAW);
		memcpy(nand.data[page], buf, RAW);
		nand.data[page][PAGE / 2] ^= 0x10;
		nand.data[page][PAGE + 8u] ^= 0x10;	// in the tag, for a page without data
		return NAND_OK;
	}
	if (fault_blocks != 0 && programs >= fault_at && !worn_program[b]) {
		fault_blocks--;
		worn_program[b] = true;
	}
	if (worn_program[b]) {
		memset(nand.data[page], 0x0F, 700);
		nand.err[page] = true;
		return NAND_FAILED;
	}
	memcpy(nand.data[page], buf, RAW);
	return NAND_OK;
}

static nand_result_t sim_erase(void *ctx, uint16_t b)
{
	bool torn;
	uint32_t first = b * ppb();
	if (b >= dev.blocks || stuck || !begin(&torn)) {
		return NAND_ERROR;
	}
	erases++;
	last_seal(b);
	nand.dirty[b] = true;
	if (!torn && worn_erase[b]) {
		return NAND_FAILED;
	}
	// A page already weak may be found in either of its states
	for (unsigned i = 0; torn && i < weaks; i++) {
		if (weak[i].page / ppb() == b) {
			bool will = rnd() & 1u;
			memcpy(nand.data[weak[i].page], will ? weak[i].will : weak[i].was, RAW);
			nand.err[weak[i].page] = will ? weak[i].will_err : weak[i].was_err;
		}
	}
	strengthen(first, ppb());
	for (uint32_t p = first; p < first + ppb(); p++) {
		if (torn) {
			memset(weaken(p)->will, 0xFF, RAW);
		} else {
			memset(nand.data[p], 0xFF, RAW);
			nand.err[p] = false;
		}
	}
	nand.next[b] = torn ? (uint16_t)ppb() : 0;
	return torn ? NAND_ERROR : NAND_OK;
}

static bool sim_block_bad(void *ctx, uint16_t b, bool *bad)
{
	*bad = nand.data[b * ppb()][PAGE] != 0xFF;	// the driver reads the mark raw
	return !off;
}

static void sim_mark_bad(void *ctx, uint16_t b)
{
	bool torn;
	uint32_t page = b * ppb();
	if (stuck || !begin(&torn)) {
		return;
	}
	bad_marks++;
	nand.dirty[b] = true;
	nand.next[b] = (uint16_t)ppb();
	if (torn) {
		strengthen(page, 1);
		weak_t *w = weaken(page);
		memset(w->will, 0, RAW);
		w->will_err = true;
		return;
	}
	strengthen(page, 1);
	memset(nand.data[page], 0, RAW);
	nand.err[page] = true;
}

static nand_dev_t dev = {
	.spare_size = SPARE, .read = sim_read, .program = sim_program, .erase = sim_erase, .block_bad = sim_block_bad,
	.mark_bad = sim_mark_bad,
};

static bool blank(const uint8_t *d, uint32_t len)
{
	return d[0] == 0xFF && memcmp(d, d + 1, len - 1u) == 0;
}

// Power on: every weak page gets its reading for this start. The pages the last cut left take draw (a cut erase: all
// of them, or a mix over the block for AS_TAG and AS_DATA); older ones take any
static void power_on(draw_t draw)
{
	off = false;
	cut_at = 0;
	for (unsigned i = 0; i < weaks; i++) {
		weak_t *w = &weak[i];
		uint8_t *d = nand.data[w->page];
		bool erase = (i > 0 && weak[i - 1].cut == w->cut) || (i + 1 < weaks && weak[i + 1].cut == w->cut);
		draw_t r = w->cut != cuts || (erase && (draw == AS_TAG || draw == AS_DATA)) ? (draw_t)(rnd() % DRAWS) : draw;
		nand.dirty[w->page / ppb()] = true;
		nand.err[w->page] = r == AS_ERROR || (r == AS_OLD ? w->was_err : w->will_err);
		memcpy(d, r == AS_OLD ? w->was : w->will, RAW);
		if (r == AS_TAG) {
			memcpy(d, w->was, PAGE / 2);
		} else if (r == AS_DATA) {
			memcpy(&d[PAGE], &w->was[PAGE], SPARE);
			d[PAGE / 2] ^= 0x10;
		} else if (r == AS_ERROR) {
			for (uint32_t k = 0; k < RAW; k += 64) {
				if (rnd() & 1u) {
					memcpy(&d[k], &w->was[k], 64);
				}
			}
		}
		// The mount looks at a block's first and last page for data of another firmware. One the cut left programmed
		// but without its tag fails its ECC there: a clean read is what the mount takes for foreign data
		// (nand-sectors.md 4)
		uint32_t at = w->page % ppb();
		if ((at == 0 || (erase && at == ppb() - 1u)) && blank(&d[PAGE], SPARE) && !blank(d, PAGE)) {
			nand.err[w->page] = true;
		}
	}
}

// --- What the region should hold, and the operations ---

static uint8_t model[MAX_SECTORS * SECTOR], model_kept[MAX_SECTORS * SECTOR];

typedef enum { DO_EDIT, DO_REPLACE, DO_ERASE } do_t;
typedef struct { do_t what; uint16_t s; uint32_t seed; } step_t;

static void content(uint8_t *b, uint32_t seed)
{
	uint32_t x = seed * 2654435761u + 1u;
	for (uint32_t i = 0; i < SECTOR; i += 4) {
		x = x * 1664525u + 1013904223u;
		memcpy(&b[i], &x, 4);
	}
	memset(&b[SECTOR - 512], 0xFF, 512);	// erased room for the small edits
}

static void step_model(const step_t *st)
{
	uint8_t *m = &model[st->s * SECTOR];
	if (st->what == DO_ERASE) {
		memset(m, 0xFF, SECTOR);
	} else if (st->what == DO_REPLACE) {
		content(m, st->seed);
	} else {
		for (unsigned i = 0; i < 16; i++) {
			m[SECTOR - 512 + st->seed % 31 * 16 + i] &= (uint8_t)(st->seed >> (i % 4));
		}
	}
}

static bool step_layer(const step_t *st)
{
	static uint8_t b[SECTOR];
	uint32_t at = st->s * SECTOR;
	tight = tight && weaks != 0;
	saving = true;
	if (st->what == DO_ERASE) {
		return layer->erase(at);
	}
	if (st->what == DO_REPLACE) {
		content(b, st->seed);
		return layer->replace(at, b);
	}
	uint32_t col = SECTOR - 512 + st->seed % 31 * 16;
	for (unsigned i = 0; i < 16; i++) {
		b[i] = (uint8_t)(model[at + col + i] & (st->seed >> (i % 4)));
	}
	return layer->write(at + col, b, 16);
}

static bool save(const step_t *st)
{
	if (!step_layer(st)) {
		return false;
	}
	step_model(st);
	return true;
}

// The sector that differs from the model, sectors for none
static uint32_t differs(void)
{
	static uint8_t b[SECTOR];
	uint32_t s = 0;
	while (s < sectors && layer->read(s * SECTOR, b, SECTOR) && memcmp(b, &model[s * SECTOR], SECTOR) == 0) {
		s++;
	}
	return s;
}

static bool matches(void) { return differs() == sectors; }

static bool start(void)
{
	saving = false;
	return layer->mount(&dev, sectors);
}

static void create(uint16_t blocks, uint16_t pages, uint16_t n)
{
	dev.blocks = blocks;
	dev.pages_per_block = pages;
	sectors = n;
	memset(&nand, 0, sizeof(nand));
	memset(nand.data, 0xFF, sizeof(nand.data));
	memset(model, 0xFF, sizeof(model));
	memset(worn_program, 0, sizeof(worn_program));
	memset(worn_erase, 0, sizeof(worn_erase));
	weaks = 0;
	off = false;
	cut_at = 0;
	violations = 0;
}

static void keep(void)
{
	kept = nand;
	memset(nand.dirty, 0, sizeof(nand.dirty));
	memcpy(model_kept, model, sectors * SECTOR);
	layer->save();
	CHECK(weaks == 0);
}

static void put_back(void)
{
	for (uint32_t b = 0; b < dev.blocks; b++) {
		if (nand.dirty[b]) {
			memcpy(nand.data[b * ppb()], kept.data[b * ppb()], ppb() * RAW);
			memcpy(&nand.err[b * ppb()], &kept.err[b * ppb()], ppb());
			nand.next[b] = kept.next[b];
			nand.dirty[b] = false;
		}
	}
	memcpy(model, model_kept, sectors * SECTOR);
	layer->restore();
	weaks = 0;
	off = false;
	cut_at = 0;
}

static step_t any_step(void)
{
	step_t st = { rnd() % 8 == 0 ? DO_ERASE : rnd() % 3 == 0 ? DO_EDIT : DO_REPLACE, (uint16_t)(rnd() % sectors), rnd() };
	return st;
}

// --- One run ---

typedef enum { GOOD, NO_START, MIXED, CHANGED, NO_SAVE, WRONG_ORDER, LIMIT, ONE_START, OUTCOMES } outcome_t;
static const char *const outcome_name[OUTCOMES] = {
	"good", "no start", "neither old nor new", "changed at a later start", "save refused", "page order", "at the known limit",
	"cut save shown before a settled start",
};

static uint32_t burst;		// the saves that reuse every spare block

// After a refused save: everything still reads as it did, now and at the next starts
static bool kept_whole(void)
{
	for (unsigned k = 0; k < 3; k++) {
		if (!matches()) {
			return false;
		}
		power_on((draw_t)(rnd() % DRAWS));
		if (!start()) {
			return false;
		}
	}
	return matches();
}

// The known limit of nand-sectors.md 7 that isn't about lost blocks: a start that couldn't finish its start step shows a
// cut save, which was never reported done, and the next start comes up without it, or the other way round. That much is
// allowed while no start has settled, for the cut save's sector alone, and only if such a start refuses every save
static struct {
	bool open, seen;	// no settled start yet; a start showed the other content
	uint32_t sector;
	uint8_t other[SECTOR];	// what the sector reads if the cut save counts the other way
} undecided;

// After a start whose content matches: is the cut save still undecided?
static void ask_settled(void)
{
	static uint8_t b[SECTOR];
	if (layer->settled()) {
		undecided.open = false;
		return;
	}
	content(b, 1);
	uint32_t next = (undecided.sector + 1u) % sectors * SECTOR;
	bool refused = !layer->replace(undecided.sector * SECTOR, b) && !layer->replace(next, b) && !layer->erase(next) &&
		       !layer->replace(undecided.sector * SECTOR, &model[undecided.sector * SECTOR]) && matches();
	CHECK(refused);
	undecided.open = undecided.open && refused;
}

// A start whose content doesn't match: is it the cut save the other way, with everything else as it was?
static bool other_way(void)
{
	static uint8_t b[SECTOR];
	uint8_t *m = &model[undecided.sector * SECTOR];
	if (!undecided.open) {
		return false;
	}
	memcpy(b, m, SECTOR);
	memcpy(m, undecided.other, SECTOR);
	memcpy(undecided.other, b, SECTOR);
	undecided.seen = true;
	return matches();
}

static outcome_t settle(const draw_t *later)
{
	for (unsigned round = 0; round < 3; round++) {
		if (round == 1) {
			step_t st = { DO_REPLACE, (uint16_t)(rnd() % sectors), rnd() };
			if (!save(&st) || !matches()) {
				return NO_SAVE;
			}
		} else if (round == 2) {
			for (uint32_t i = 0; i < burst; i++) {
				step_t st = any_step();
				if (!save(&st)) {
					return NO_SAVE;
				}
			}
		}
		for (unsigned k = 0; k < 2; k++) {
			power_on(round == 0 ? later[k] : (draw_t)(rnd() % DRAWS));
			if (!start()) {
				return NO_START;
			}
			if (!matches() && !other_way()) {
				return CHANGED;
			}
			if (undecided.open) {
				ask_settled();
			}
		}
	}
	return violations != 0 ? WRONG_ORDER : undecided.seen ? ONE_START : GOOD;
}

// Operation steps[0..n) cut at its operation at[0], then a start cut at at[1] and so on (0 or past the start's end: not
// cut, and the run goes on from there). draws[i]: how the page cut last reads at start i
static outcome_t run(const step_t *steps, unsigned n, const uint32_t *at, unsigned chain, const draw_t *draws)
{
	unsigned done = 0;
	violations = 0;
	cut_at = ops + at[0];
	while (done < n && save(&steps[done])) {
		done++;
	}
	unsigned i = 1;
	for (;; i++) {
		power_on(draws[i - 1]);
		cut_at = i < chain && at[i] != 0 ? ops + at[i] : 0;
		bool ok = start();
		if (!off) {
			if (!ok) {
				return NO_START;
			}
			break;
		}
	}
	cut_at = 0;
	// The saves reported done are there, and of the others the first few or none
	const step_t *cut = done < n ? &steps[done] : NULL;
	undecided.open = cut != NULL;
	undecided.seen = false;
	if (cut != NULL) {
		static uint8_t was[SECTOR];
		uint8_t *m = &model[cut->s * SECTOR];
		undecided.sector = cut->s;
		memcpy(was, m, SECTOR);
		step_model(cut);
		memcpy(undecided.other, m, SECTOR);
		memcpy(m, was, SECTOR);
		if (!matches()) {
			memcpy(undecided.other, was, SECTOR);
			step_model(&steps[done++]);
		}
	}
	while (!matches()) {
		if (done == n) {
			return MIXED;
		}
		undecided.open = false;		// a save after the cut one: never to be undone
		step_model(&steps[done++]);
	}
	if (undecided.open) {
		ask_settled();
	}
	return settle(&draws[i]);
}

// --- Counting ---

typedef struct { const char *name; uint32_t runs, by[OUTCOMES]; } tally_t;

static uint32_t one_start;	// runs that ended as ONE_START, in all sets

static uint32_t wrong(const tally_t *t) { return t->runs - t->by[GOOD] - t->by[LIMIT] - t->by[ONE_START]; }

static void count(tally_t *t, outcome_t o)
{
	t->runs++;
	t->by[o != GOOD && o != WRONG_ORDER && o != ONE_START && tight ? LIMIT : o]++;
	one_start += o == ONE_START;
}

static void report(const tally_t *t, const char *set)
{
	printf("  %-46s %-12s %7u runs, %u wrong", t->name, set, (unsigned)t->runs, (unsigned)wrong(t));
	for (unsigned o = 1; o < OUTCOMES; o++) {
		if (t->by[o] != 0) {
			printf("; %s %u", outcome_name[o], (unsigned)t->by[o]);
		}
	}
	printf("\n");
	fflush(stdout);
	if (layer == &layer_tree) {
		CHECK(wrong(t) == 0);
	}
}

// --- The operations under test ---

typedef enum { OP_EDIT, OP_REPLACE, OP_TWO, OP_ERASE, OP_GC, OP_LEVEL, OPS } op_t;
static const char *const op_name[OPS] = {
	"small edit", "sector replace", "two-sector edit", "erase record", "garbage collection", "wear leveling",
};

// Random saves with a start now and then, until the operation to test is next: the flash and the layer's RAM are kept
// there. Returns the number of steps, 0 when it never came
static unsigned prepare(op_t op, step_t *steps, uint32_t *op_count, uint32_t history)
{
	for (uint32_t s = 0; s < sectors; s++) {
		step_t st = { DO_REPLACE, (uint16_t)s, rnd() };
		CHECK(save(&st));
	}
	for (uint32_t i = 0; i < history; i++) {
		step_t st = any_step();
		CHECK(save(&st));
		if (i % 23 == 22) {
			power_on(AS_OLD);
			CHECK(start());
		}
	}
	for (uint32_t i = 0; i < 20000; i++) {
		unsigned n = 1;
		steps[0] = any_step();
		if (op == OP_EDIT || op == OP_REPLACE || op == OP_TWO) {
			steps[0].what = op == OP_EDIT ? DO_EDIT : DO_REPLACE;
		} else if (op == OP_ERASE) {
			steps[0].what = DO_ERASE;
		}
		if (op == OP_TWO) {
			steps[1] = (step_t){ DO_REPLACE, (uint16_t)((steps[0].s + 1u) % sectors), rnd() };
			n = 2;
		}
		nand_sectors_stats_t a, b;
		keep();
		layer->stats(&a);
		uint32_t first = ops;
		bool ok = save(&steps[0]) && (n < 2 || save(&steps[1]));
		CHECK(ok);
		layer->stats(&b);
		*op_count = ops - first;
		// The erase and the edit count only when they write; collection and leveling are cases of their own
		bool want = op == OP_GC ? b.gc_blocks != a.gc_blocks && b.leveled == a.leveled :
			    op == OP_LEVEL ? b.leveled != a.leveled :
			    *op_count >= n && b.gc_blocks == a.gc_blocks && b.writes == a.writes + n;
		if (want) {
			put_back();
			return n;
		}
		if (!ok) {
			return 0;
		}
	}
	printf("  %s: never came up\n", op_name[op]);
	failures++;
	return 0;
}

typedef struct { uint16_t blocks, pages, sectors; const char *name; } region_t;

static unsigned set_up(const region_t *g, op_t op, uint32_t seed, step_t *steps, uint32_t *op_count)
{
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	CHECK(start());
	burst = (uint32_t)(g->blocks - 2u * g->sectors / g->pages) * g->pages / 2u + 8u;
	return prepare(op, steps, op_count, g->sectors * 2u + rnd() % 40u);
}

// Every cut point of the operation, with every reading at the next three starts. Then every cut point of the start after
// it as well, with every reading of the first cut and of the second at the start that follows each, and drawn ones later.
// every 0: all of that. 1: the reading after the second cut is drawn too (collection and leveling have five times the
// cut points). More: only one second cut in so many, and above 12 one first cut in 16
static void every_cut(const region_t *g, op_t op, uint32_t seed, unsigned every)
{
	char name[64];
	step_t steps[2];
	uint32_t n_ops;
	unsigned n = set_up(g, op, seed, steps, &n_ops);
	if (n == 0) {
		return;
	}
	snprintf(name, sizeof(name), "%s, %s", op_name[op], g->name);
	tally_t one = { .name = name }, two = { .name = name };
	for (uint32_t k = 1; k <= n_ops; k++) {
		for (unsigned d = 0; d < DRAWS * DRAWS * DRAWS; d++) {
			if (every > 12 && rnd() % (every > 96 ? 64u : 16u) != 0) {
				continue;
			}
			draw_t draws[] = { d % DRAWS, d / DRAWS % DRAWS, d / DRAWS / DRAWS };
			put_back();
			count(&one, run(steps, n, &k, 1, draws));
		}
	}
	report(&one, every > 12 ? "1 cut, part" : "1 cut");
	bool full = every == 0;
	for (uint32_t k = 1; k <= n_ops; k++) {
		for (unsigned d0 = 0; d0 < DRAWS; d0++) {
			uint32_t in_start = 0;
			put_back();
			cut_at = ops + k;
			for (unsigned i = 0; i < n && step_layer(&steps[i]); i++) {
			}
			uint32_t r = rng;
			power_on(d0);
			uint32_t first = ops;
			start();
			in_start = ops - first;
			for (uint32_t k2 = 1; k2 <= in_start; k2++) {
				for (unsigned d = 0; d < (full ? DRAWS : 1u); d++) {
					if (every > 1 && rnd() % every != 0) {
						continue;
					}
					draw_t draws[] = { d0, full ? d : rnd() % DRAWS, rnd() % DRAWS, rnd() % DRAWS };
					uint32_t at[] = { k, k2 };
					uint32_t go_on = rng;
					put_back();
					rng = r;
					outcome_t o = run(steps, n, at, 2, draws);
					rng = go_on + 0x9E3779B9u;
					count(&two, o);
				}
			}
		}
	}
	report(&two, full ? "2 cuts" : every == 1 ? "2 cuts, part" : "2 cuts, few");
}

static unsigned looks = 3000;	// saves tried to reach a place in aimed(); the quick run gives up sooner

// Two cuts aimed at the start step, in a region of any fullness: the first at every operation of the first saves after a
// start step and of saves that collect garbage, the second at every operation of the start that follows. A save cut at
// once after a start step that filled half its block, then a cut at a seal of the next start, comes with every reading:
// that start once took the finished start block for unfinished, and what didn't fit was lost. draws: readings
// tried for each pair, drawn. every: one pair in so many. third: one run in so many gets another cut in the start after.
// gone: blocks of the full region that go bad first. With fewer than 3 spare a save may be refused, but then everything
// stays as it was, at every start
static void aimed(const region_t *g, uint32_t seed, unsigned gone, unsigned places, unsigned draws, unsigned every,
		  unsigned third)
{
	char name[64];
	snprintf(name, sizeof(name), "aimed, %s%s", g->name, gone == 0 ? "" : gone == 1 ? ", 1 gone" : ", 2 gone");
	tally_t two = { .name = name }, three = { .name = name };
	uint32_t refused = 0;
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	CHECK(start());
	for (uint32_t s = 0; s < g->sectors; s++) {
		step_t st = { DO_REPLACE, (uint16_t)s, rnd() };
		CHECK(save(&st));
	}
	for (unsigned k = 0; k < gone; k++) {
		uint32_t b, before = bad_marks;
		do {
			b = rnd() % g->blocks;
		} while (worn_erase[b]);
		worn_erase[b] = worn_program[b] = true;
		for (unsigned i = 0; i < 4000 && bad_marks == before; i++) {
			step_t st = any_step();
			if (!save(&st) && !layer->settled()) {
				CHECK(start());		// given up: the next start settles it to old or new
				if (!matches()) {
					step_model(&st);
				}
			}
		}
		CHECK(bad_marks != before && matches());
	}
	burst = 0;
	for (unsigned place = 0; place < places; place++) {
		// Up to the next place: after a start that wrote, 0 to 3 saves on. Every other place collects garbage. Every
		// fourth is the first save after a start that collected garbage too, so that its block is half full or more
		bool gc = place % 2 == 0, heavy = place % 4 == 1;
		step_t st = { 0 };
		uint32_t n_ops = 0;
		for (unsigned i = 0; i < looks && n_ops == 0; i++) {
			if (!gc || i % 9 == 8) {
				for (unsigned k = rnd() % 5u + 1u; k > 0; k--) {
					st = any_step();
					save(&st);
				}
				uint32_t p = programs;
				bool whole = start() && matches();
				CHECK(whole);
				if (!whole) {
					place = places;		// lost without a cut: nothing after this would tell more
					break;
				}
				if (heavy && programs - p < ppb() / 2u) {
					continue;
				}
				for (unsigned k = place / 2u % 4u; !gc && !heavy && k > 0; k--) {
					st = any_step();
					save(&st);
				}
			}
			nand_sectors_stats_t a, b;
			st = any_step();
			keep();
			layer->stats(&a);
			uint32_t first = ops;
			bool ok = save(&st);
			layer->stats(&b);
			if (ok && ops - first >= 2u && (!gc || b.gc_blocks != a.gc_blocks)) {
				n_ops = ops - first;
				put_back();
			}
		}
		if (n_ops == 0) {
			continue;		// every save refused, or nothing to collect
		}
		for (uint32_t k = 1; k <= n_ops; k++) {
			for (unsigned d0 = 0; d0 < DRAWS; d0++) {
				put_back();
				cut_at = ops + k;
				step_layer(&st);
				uint32_t r = rng;
				power_on((draw_t)d0);
				uint32_t first = ops;
				start();
				uint32_t in_start = ops - first;
				// A save cut at once after a heavy start, then the two seals of the next start: every reading, always
				uint32_t sealing = heavy && k == 1 && in_start >= 2u ? 2u * DRAWS : 0;
				for (uint32_t i = 0; i < sealing + in_start * draws; i++) {
					bool seal = i < sealing;
					if (!seal && rnd() % every != 0) {
						continue;
					}
					draw_t d[] = { (draw_t)d0, (draw_t)(seal ? i % DRAWS : rnd() % DRAWS), (draw_t)(rnd() % DRAWS),
						       (draw_t)(rnd() % DRAWS), (draw_t)(rnd() % DRAWS) };
					bool more = !seal && third != 0 && rnd() % third == 0;
					uint32_t at[] = { k, seal ? in_start - i / DRAWS : (i - sealing) / draws + 1u,
							  more ? 1u + rnd() % (in_start + 2u) : 0 };
					uint32_t go_on = rng;
					put_back();
					rng = r;
					outcome_t o = run(&st, 1, at, more ? 3 : 2, d);
					rng = go_on + 0x9E3779B9u;
					if (o == NO_SAVE && gone != 0) {
						refused++;
						o = !kept_whole() ? CHANGED : undecided.seen ? ONE_START : GOOD;
					}
					count(more ? &three : &two, o);
				}
			}
		}
		put_back();
	}
	if (two.runs == 0) {
		printf("  %-46s no save works, all data readable\n", name);
		CHECK(gone != 0 && kept_whole());
		return;
	}
	report(&two, every > 1 ? "2 cuts, part" : "2 cuts");
	if (three.runs != 0) {
		report(&three, "3 cuts, part");
	}
	if (refused != 0) {
		printf("  %-46s in %u of these the next save was refused, all data readable\n", name, (unsigned)refused);
	}
}

// Random chains of cuts: the operation, then up to longest - 1 starts in a row; the cut point and the readings drawn
static void chains(const region_t *g, uint32_t seed, unsigned longest, uint32_t runs, uint32_t per_state)
{
	char name[64];
	snprintf(name, sizeof(name), "%u to %u cuts in a row, %s", longest > 2 ? 3u : 2u, longest, g->name);
	tally_t t = { .name = name };
	step_t steps[2];
	uint32_t n_ops = 0;
	unsigned n = 0;
	for (uint32_t i = 0; i < runs; i++) {
		if (i % per_state == 0) {
			n = set_up(g, (op_t)(i / per_state % OPS), seed + i, steps, &n_ops);
			if (n == 0) {
				return;
			}
		}
		draw_t draws[16];
		uint32_t at[16];
		unsigned chain = longest > 2 ? 3u + rnd() % (longest - 2u) : 2u;
		for (unsigned k = 0; k < 16; k++) {
			draws[k] = rnd() % DRAWS;
			at[k] = 1u + rnd() % (k == 0 ? n_ops : 9u);
		}
		put_back();
		count(&t, run(steps, n, at, chain, draws));
	}
	report(&t, "sample");
}

// Cuts in a long life: saves, cuts in saves and in starts, no snapshot between them, so weak pages of many cuts are
// there together. bad: blocks that go bad on the way
static void life(const region_t *g, uint32_t seed, uint32_t rounds, unsigned bad)
{
	char name[64];
	snprintf(name, sizeof(name), "long life, %u bad, %s", bad, g->name);
	tally_t t = { .name = name };
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	CHECK(start());
	for (uint32_t s = 0; s < sectors; s++) {
		step_t st = { DO_REPLACE, (uint16_t)s, rnd() };
		CHECK(save(&st));
	}
	unsigned worn = 0;
	for (uint32_t i = 0; i < rounds; i++) {
		if (worn < bad && i > rounds / 4 && rnd() % 8 == 0) {
			uint32_t b = rnd() % dev.blocks;
			if (!worn_erase[b] && !worn_program[b]) {
				(rnd() & 1u ? worn_erase : worn_program)[b] = true;
				worn++;
			}
		}
		step_t st = { 0 };
		bool ok = true;
		cut_at = ops + 1u + rnd() % 60u;
		while (ok) {
			st = any_step();
			ok = save(&st);
			if (!ok && !off) {
				count(&t, NO_SAVE);
				report(&t, "sample");
				return;
			}
		}
		do {
			power_on(rnd() % DRAWS);
			cut_at = rnd() % 2 == 0 ? ops + 1u + rnd() % 9u : 0;
			ok = start();
		} while (off);
		cut_at = 0;
		outcome_t o = ok ? GOOD : NO_START;
		if (ok && !matches()) {
			step_model(&st);
			o = matches() ? GOOD : MIXED;
		}
		for (unsigned k = 0; k < 2 && o == GOOD; k++) {
			power_on(rnd() % DRAWS);
			o = !start() ? NO_START : !matches() ? CHANGED : GOOD;
		}
		st = any_step();
		if (o == GOOD && !save(&st)) {
			o = NO_SAVE;
		}
		count(&t, violations != 0 ? WRONG_ORDER : o);
		if (o != GOOD) {
			break;		// what follows a loss says nothing new
		}
	}
	report(&t, "sample");
}

// --- Bad blocks until saves stop ---

static void bad_until_stop(const region_t *g, uint32_t seed)
{
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	CHECK(start());
	for (uint32_t s = 0; s < sectors; s++) {
		step_t st = { DO_REPLACE, (uint16_t)s, rnd() };
		CHECK(save(&st));
	}
	uint32_t needed = (2u * g->sectors + g->pages - 1u) / g->pages;
	for (uint32_t bad = 0; bad <= g->blocks - needed; bad++) {
		uint32_t saved = 0, refused = 0;
		last_opened = 0;
		for (uint32_t i = 0; i < 200 && refused == 0; i++) {
			step_t st = any_step();
			cut_at = i % 5 == 4 ? ops + 1u + rnd() % 20u : 0;
			bool ok = save(&st);
			if (ok) {
				saved++;
			} else if (!off) {
				refused++;
			}
			if (off || i % 11 == 10) {
				bool cut = off;
				do {
					power_on(rnd() % DRAWS);
					cut_at = rnd() % 3 == 0 ? ops + 1u + rnd() % 9u : 0;
					ok = start();
				} while (off);
				CHECK(ok);
				if (cut && !matches()) {
					step_model(&st);
				}
			}
			cut_at = 0;
			if (!matches()) {
				printf("  %s: %u blocks good, data needs %u: loss after cuts%s\n", g->name,
				       (unsigned)(g->blocks - bad), (unsigned)needed, tight ? ", at the known limit" : "");
				CHECK(tight);
				return;
			}
		}
		// Everything saved stays readable, also at the next starts
		for (unsigned k = 0; k < 3; k++) {
			power_on(rnd() % DRAWS);
			CHECK(start() && matches());
		}
		if (refused != 0) {
			printf("  %s: %u blocks good, data needs %u: saves stop after %u more, all data readable\n", g->name,
			       (unsigned)(g->blocks - bad), (unsigned)needed, (unsigned)saved);
			CHECK(g->blocks - bad - needed < 3);
			return;
		}
		printf("  %s: %u blocks good, data needs %u: %u saves, all worked, %u opened the last free block\n", g->name,
		       (unsigned)(g->blocks - bad), (unsigned)needed, (unsigned)saved, (unsigned)last_opened);
		// One more block wears out, any that isn't yet
		uint32_t b;
		do {
			b = rnd() % g->blocks;
		} while (worn_erase[b]);
		worn_erase[b] = worn_program[b] = true;
		uint32_t before = bad_marks;
		for (uint32_t i = 0; i < 4000 && bad_marks == before; i++) {
			step_t st = any_step();
			if (!save(&st)) {
				break;
			}
		}
	}
}

// Almost no good block to spare: garbage collection can't get the blocks it wants free, and must not move pages at every
// save for nothing. Each page moved is one more that a power cut can hit
static void lean(const region_t *g, uint32_t seed, uint32_t most)
{
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	CHECK(start());
	for (uint32_t s = 0; s < sectors; s++) {
		step_t st = { DO_REPLACE, (uint16_t)s, rnd() };
		CHECK(save(&st));
	}
	uint32_t before = programs, saves = 400;
	for (uint32_t i = 0; i < saves; i++) {
		step_t st = { DO_REPLACE, (uint16_t)(rnd() % sectors), rnd() };
		CHECK(save(&st));
	}
	CHECK(matches());
	uint32_t each = (programs - before) / saves;
	CHECK(each <= most);
	printf("  %s, almost no block to spare: %u page programs a save\n", g->name, (unsigned)each);
}

// --- The released layer's flash, and back ---

static void versions(const region_t *g, uint32_t seed, uint32_t rounds)
{
	const nand_layer_t *from[] = { &layer_released, &layer_tree };
	for (unsigned way = 0; way < 2; way++) {
		tally_t clean = { .name = way == 0 ? "released to this layer" : "this layer to released" };
		tally_t cut = { .name = way == 0 ? "released, cut, to this layer" : "this layer, cut, to released" };
		for (uint32_t i = 0; i < rounds; i++) {
			layer = from[way];
			rng = seed + i;
			create(g->blocks, g->pages, g->sectors);
			CHECK(start());
			for (uint32_t k = 0; k < g->sectors * 2u + rnd() % 300u; k++) {
				step_t st = any_step();
				CHECK(save(&st));
				if (k % 29 == 28) {
					CHECK(start());
				}
			}
			step_t st = { 0 };
			if (i % 2 == 1) {
				do {
					st = any_step();
					cut_at = ops + 1u + rnd() % 4u;
				} while (save(&st));
				power_on(rnd() % DRAWS);
				if (way == 1 && rnd() % 2 == 0) {	// the start step cut as well: the released layer reads what it left
					cut_at = ops + 1u + rnd() % 6u;
					start();
					power_on(rnd() % DRAWS);
				}
			}
			layer = from[1u - way];
			bool ok = start();
			outcome_t o = !ok ? NO_START : GOOD;
			if (ok && !matches()) {
				if (i % 2 == 1) {
					step_model(&st);
				}
				o = matches() ? GOOD : MIXED;
			}
			// Saves on both, and the way back
			for (unsigned k = 0; k < 60 && o == GOOD; k++) {
				step_t s2 = any_step();
				o = save(&s2) ? GOOD : NO_SAVE;
			}
			if (o == GOOD && i % 2 == 0) {
				layer = from[way];
				o = start() && matches() ? GOOD : CHANGED;
			}
			tally_t *t = i % 2 == 1 ? &cut : &clean;
			count(t, violations != 0 ? WRONG_ORDER : o);
		}
		layer = &layer_tree;
		report(&clean, "sample");
		// The released layer keeps its own gap: without a free block it can refuse a save after a cut
		uint32_t gap = way == 1 && g->blocks * g->pages < 2u * g->sectors + 4u * g->pages ? cut.by[NO_SAVE] : 0;
		cut.by[NO_SAVE] -= gap;
		cut.runs -= gap;
		report(&cut, "sample");
		if (gap != 0) {
			printf("  %-46s %u more runs: the released layer had no block left to save to, all data readable\n",
			       cut.name, (unsigned)gap);
		}
	}
}

// --- What a finished start read stays ---

// The first of steps[0..n) that make the model what the region holds now. False if none do
static bool follow(const step_t *steps, unsigned n)
{
	unsigned done = 0;
	while (!matches()) {
		if (done == n) {
			return false;
		}
		step_model(&steps[done++]);
	}
	return true;
}

// The promise to the layer's callers (nand-sectors.md 7): once a start has finished its start step, every sector reads
// at all later starts what it read at that one, until it is written again. A save is cut at each of its operations, with
// each reading at the next start, and nothing is saved afterwards: only starts, each with new readings of the cut pages.
// In every other run the next start is cut too. In every third the chip takes nothing at one start: that start can't
// finish. It must read old or new, refuse saves, and call nothing saved that a later start then reads differently
static void promise(const region_t *g, op_t op, uint32_t seed, unsigned rounds, unsigned every)
{
	char name[64];
	snprintf(name, sizeof(name), "%s, only starts, %s", op_name[op], g->name);
	tally_t t = { .name = name }, held = { .name = name };
	step_t steps[2];
	uint32_t n_ops;
	unsigned n = set_up(g, op, seed, steps, &n_ops);
	for (uint32_t i = 0; n != 0 && i < n_ops * DRAWS * rounds; i += every) {
		static uint8_t b[SECTOR];
		put_back();
		violations = 0;
		cut_at = ops + 1u + i / DRAWS % n_ops;
		save(&steps[0]);
		power_on((draw_t)(i % DRAWS));
		outcome_t o = GOOD;
		bool sure = false;		// the region said that it holds this content
		if (i % 3 == 0) {
			uint32_t at = steps[0].s * SECTOR;
			step_t other = { DO_REPLACE, (uint16_t)((steps[0].s + 1u) % sectors), rnd() };
			stuck = true;
			o = !start() ? NO_START : !follow(steps, n) ? MIXED : step_layer(&other) ? WRONG_ORDER : GOOD;
			// Saving what is there already: a yes means that it stays
			CHECK(layer->read(at, b, SECTOR));
			sure = blank(b, SECTOR) ? layer->erase(at) : layer->replace(at, b);
			stuck = false;
			CHECK(layer != &layer_tree || layer->settled() == sure);
			if (!sure) {
				memcpy(model, model_kept, sectors * SECTOR);
			}
			power_on((draw_t)(rnd() % DRAWS));
		}
		for (bool cut = i % 2 == 0; o == GOOD; cut = false) {
			cut_at = cut ? ops + 1u + rnd() % 8u : 0;
			bool ok = start();
			if (!off) {
				o = ok ? GOOD : NO_START;
				break;
			}
			power_on((draw_t)(rnd() % DRAWS));
		}
		cut_at = 0;
		CHECK(layer->settled());
		if (o == GOOD && !follow(steps, sure ? 0 : n)) {
			o = sure ? CHANGED : MIXED;
		}
		for (unsigned k = 0; k < 6 && o == GOOD; k++) {
			power_on((draw_t)(rnd() % DRAWS));
			o = !start() ? NO_START : !matches() ? CHANGED : GOOD;
			CHECK(layer->settled());
		}
		count(i % 3 == 0 ? &held : &t, o == GOOD && violations != 0 ? WRONG_ORDER : o);
	}
	report(&t, "6 starts");
	report(&held, "1 can't write");
}

// No block to write to: every erase fails, so the first start after a cut save retires each free block it tries. The
// region reads old or new, says that it isn't settled and refuses every save, at this start and at the later ones
static void no_free_block(const region_t *g, uint32_t seed)
{
	step_t steps[2];
	uint32_t n_ops, unsettled = 0;
	unsigned n = set_up(g, OP_REPLACE, seed, steps, &n_ops);
	CHECK(layer->settled());
	for (unsigned d = 0; n != 0 && d < DRAWS * DRAWS; d++) {
		put_back();
		cut_at = ops + n_ops;		// the second page: the first one names the sector
		save(&steps[0]);
		for (uint32_t b = 0; b < g->blocks; b++) {
			worn_erase[b] = true;
		}
		for (unsigned k = 0; k < 3; k++) {
			step_t other = { DO_REPLACE, (uint16_t)((steps[0].s + 1u) % sectors), rnd() };
			power_on((draw_t)(k == 0 ? d % DRAWS : k == 1 ? d / DRAWS : rnd() % DRAWS));
			CHECK(start() && follow(steps, n));
			CHECK(!layer->settled() && !step_layer(&other));
			unsettled += !layer->settled();
			memcpy(model, model_kept, sectors * SECTOR);
		}
		memset(worn_erase, 0, sizeof(worn_erase));
	}
	printf("  no free block, %s: %u starts not settled, old or new read, no save\n", g->name, (unsigned)unsettled);
}

// --- A page or a block that fails without a power cut ---

typedef struct { uint32_t pages, blocks; bool half; } fault_t;

static void arm(const fault_t *f, uint32_t at)
{
	fault_at = programs + 1u + at;
	fault_pages = f->pages;
	fault_blocks = f->blocks;
	fault_half = f->half;
}

// Did the faults leave too few blocks? None is free, or only the last one, which can hold the only finished copy of a
// sector whose newest record is a cut one: it isn't erased then, all reads and saves are refused
static bool worn_out(const fault_t *f)
{
	nand_sectors_stats_t st;
	layer->stats(&st);
	return f->blocks != 0 && st.blocks_free <= 1;
}

// Later starts, with a save after the first that finishes: the region holds the old or the new content for good, and it
// saves again. A start that met bad blocks in all its attempts stays open, reads old or new and retires them: the next
// one finishes, unless they were the last ones
static outcome_t goes_on(const step_t *steps, unsigned n, const fault_t *f)
{
	outcome_t o = GOOD;
	bool sure = false;
	for (unsigned k = 0; k < 6 && o == GOOD; k++) {
		power_on((draw_t)(rnd() % DRAWS));
		o = !start() ? NO_START : !follow(steps, sure ? 0 : n) ? (sure ? CHANGED : MIXED) : GOOD;
		if (o == GOOD && !layer->settled()) {
			CHECK(f->blocks != 0 && (k == 0 || worn_out(f)));
			if (n != 0) {
				memcpy(model, model_kept, sectors * SECTOR);
			}
		} else if (o == GOOD && !sure) {
			sure = true;
			step_t next = any_step();
			o = save(&next) ? GOOD : NO_SAVE;
		}
	}
	return o;
}

// One save, with the fault at each of its programs, its garbage collection's copies included. One failure, or two in the
// first pages of a record: a retry gets past them, and saves go on. More: the save fails, the session reads the old content and saves
// nothing more, and the next start settles it. The same faults then in the start step after a cut save
static void faults(const region_t *g, op_t op, uint32_t seed, unsigned rounds, unsigned every)
{
	const fault_t all[] = {
		{ 1, 0, false }, { 1, 0, true }, { 2, 0, true }, { 0, 1, false },	// a retry gets past these (the third: or not)
		{ 3, 0, false }, { 3, 0, true }, { 1000, 0, true }, { 0, 3, false },
	};
	char name[64];
	step_t steps[2];
	uint32_t n_ops, before, given_up = 0, passed = 0, start_passed = 0, start_open = 0, few = 0;
	snprintf(name, sizeof(name), "%s, bad pages and blocks, %s", op_name[op], g->name);
	tally_t t = { .name = name };
	unsigned n = set_up(g, op, seed, steps, &n_ops);
	before = programs;
	CHECK(n == 0 || save(&steps[0]));
	uint32_t n_programs = programs - before;
	for (uint32_t i = 0; n != 0 && i < n_programs * 8u * rounds; i += every) {
		const fault_t *f = &all[i % 8];
		if (f->blocks > 1 && g->blocks < 32) {
			continue;		// the small regions haven't that many blocks to lose
		}
		put_back();
		violations = 0;
		arm(f, i / 8 % n_programs);
		bool ok = save(&steps[0]);
		bool hit = fault_pages != f->pages || fault_blocks != f->blocks;
		fault_pages = fault_blocks = 0;
		outcome_t o = matches() ? GOOD : MIXED;
		// Two second pages in a row: both blocks stay as they are until the save is done, and a third one would be
		// the one a start needs
		CHECK(ok || i % 8 >= 4 || i % 8 == 2);
		CHECK(layer != &layer_tree || layer->settled() == ok);
		for (unsigned k = 0; k < 12 && o == GOOD; k++) {
			step_t next = any_step();
			bool saved = save(&next);
			o = saved != ok && layer == &layer_tree ? NO_SAVE : !matches() ? MIXED : GOOD;
		}
		given_up += !ok;
		passed += ok && hit;
		if (o == GOOD) {
			o = goes_on(steps, ok ? 0 : n, f);
		}
		if (o == NO_SAVE && worn_out(f)) {
			few++;		// the last free blocks went bad (nand-sectors.md 7, known limits): all content reads
			o = GOOD;
		}
		count(&t, o == GOOD && violations != 0 ? WRONG_ORDER : o);
		memset(worn_program, 0, sizeof(worn_program));

		// In the start step
		put_back();
		violations = 0;
		cut_at = ops + 1u + rnd() % n_ops;
		save(&steps[0]);
		power_on((draw_t)(rnd() % DRAWS));
		arm(f, rnd() % 8u);
		o = !start() ? NO_START : !follow(steps, n) ? MIXED : GOOD;
		hit = fault_pages != f->pages || fault_blocks != f->blocks;
		fault_pages = fault_blocks = 0;
		CHECK(i % 8 >= 3 || layer->settled());	// a bad block can take the last free one: the next start then
		if (layer->settled()) {
			start_passed += hit;
			step_t next = any_step();
			o = o != GOOD ? o : save(&next) ? goes_on(steps, 0, f) : NO_SAVE;
		} else {
			start_open++;
			step_t next = any_step();
			CHECK(!save(&next));
			memcpy(model, model_kept, sectors * SECTOR);
			o = o != GOOD ? o : goes_on(steps, n, f);
		}
		if (o == NO_SAVE && worn_out(f)) {
			few++;		// the last free blocks went bad (nand-sectors.md 7, known limits): all content reads
			o = GOOD;
		}
		count(&t, o == GOOD && violations != 0 ? WRONG_ORDER : o);
		memset(worn_program, 0, sizeof(worn_program));
	}
	report(&t, "6 starts");
	printf("    a retry got past %u faults in a save and %u in a start; %u saves and %u starts were given up\n",
	       (unsigned)passed, (unsigned)start_passed, (unsigned)given_up, (unsigned)start_open);
	if (few != 0) {
		printf("    %u runs ended with a refused save, all data readable: the bad blocks were the last free ones\n",
		       (unsigned)few);
	}
}

// --- A start with nothing to do ---

static void quiet_start(const region_t *g, uint32_t seed, uint32_t rounds)
{
	rng = seed;
	create(g->blocks, g->pages, g->sectors);
	uint32_t before = ops;
	CHECK(start() && ops == before);	// a blank region
	uint32_t most = 0, most_erases = 0;
	for (uint32_t i = 0; i < rounds; i++) {
		for (uint32_t k = rnd() % 40u + 1u; k > 0; k--) {
			step_t st = any_step();
			CHECK(save(&st));
		}
		uint32_t p = programs, e = erases;
		CHECK(start() && matches());
		most = programs - p > most ? programs - p : most;
		most_erases = erases - e > most_erases ? erases - e : most_erases;
		before = ops;
		CHECK(start() && start() && matches());
		CHECK(ops == before);
	}
	printf("  %s: a start after saves takes up to %u page programs and %u erases, the starts after it none\n", g->name,
	       (unsigned)most, (unsigned)most_erases);
}

// --- Parts ---

static const region_t small = { 10, 16, 40, "10x16, 5 spare" }, spare3 = { 8, 16, 40, "8x16 full, 3 spare" },
	near = { 8, 16, 36, "8x16 nearly full" }, tiny = { 6, 8, 12, "6x8 full, 3 spare" },
	radio = { 32, 64, 608, "32x64 full (radio)" }, radio_near = { 32, 64, 500, "32x64 nearly full" };

int main(int argc, char **argv)
{
	const char *part = argc > 1 ? argv[1] : "all";
	bool all = strcmp(part, "all") == 0;
	uint32_t scale = argc > 2 ? (uint32_t)atoi(argv[2]) : 1u;	// 0: the quick run. 2 and up: more of the samples
	uint32_t n = scale == 0 ? 1u : 5u * scale;
	// The quick run has every operation and every fault in the small regions. The region the radios have takes most of
	// the time: there it does the versions and quiet starts, and nandLivesTest does lives
	bool size = scale != 0;
	looks = scale == 0 ? 300 : looks;
	if (argc > 3 && strcmp(argv[3], "released") == 0) {
		layer = &layer_released;		// shows what the released layer does under the same model
	}
	printf("nandPowerTest %s, %s\n", part, layer->name);
	const region_t *const cut_regions[] = { &small, &spare3, &tiny };
	for (op_t op = 0; op < OPS; op++) {
		for (unsigned g = 0; g < 3; g++) {
			char name[8];
			snprintf(name, sizeof(name), "cut%u%c", (unsigned)op, 'a' + g);
			if (all || strncmp(part, name, strlen(part)) == 0) {
				every_cut(cut_regions[g], op, 100u * g + 101u + op,
					  scale == 0 ? (op < OP_GC ? 24u : 384u) : op < OP_GC || scale > 1 ? 0u : 1u);
			}
		}
	}
	if (all || strcmp(part, "chain2") == 0) {
		chains(&spare3, 1000, 2, scale == 0 ? 50 : 600 * n, 50);
	}
	if (all || strcmp(part, "chain8a") == 0) {
		chains(&spare3, 2000, 8, scale == 0 ? 50 : 600 * n, 50);
	}
	if (all || strcmp(part, "chain8b") == 0) {
		chains(&near, 3000, 8, scale == 0 ? 50 : 600 * n, 50);
	}
	if (all || strcmp(part, "chain8c") == 0) {
		chains(&tiny, 4000, 8, scale == 0 ? 50 : 600 * n, 50);
	}
	if (all || strcmp(part, "aim1") == 0) {
		aimed(&spare3, 13000, 0, scale == 0 ? 1 : 16 * scale, 1, scale == 0 ? 40 : 1, 8);
	}
	if (size && (all || strcmp(part, "aim4") == 0)) {
		aimed(&spare3, 13100, 1, 16 * scale, 1, 1, 8);
		aimed(&spare3, 13200, 2, 4, 1, 1, 8);
	}
	if (all || strcmp(part, "aim2") == 0) {
		aimed(&tiny, 13300, 0, scale == 0 ? 4 : 80 * scale, 1, scale == 0 ? 10 : 1, 8);
		aimed(&tiny, 13400, 1, scale == 0 ? 4 : 80 * scale, 1, scale == 0 ? 10 : 1, 8);
		aimed(&tiny, 13500, 2, scale == 0 ? 1 : 4, 1, 1, 8);
	}
	if (size && (all || strcmp(part, "aim3") == 0)) {
		aimed(&radio, 13607, 0, 32 * scale, 1, 6, 8);
	}
	if (size && (all || strcmp(part, "radio") == 0)) {
		chains(&radio, 5000, 2, 6 * n, 10);
		chains(&radio, 6000, 6, 6 * n, 10);
		chains(&radio_near, 7000, 6, 6 * n, 10);
	}
	if (all || strcmp(part, "life") == 0) {
		uint32_t saves = scale == 0 ? 100 : 400;
		for (uint32_t i = 0; i < (scale == 0 ? 1u : 4 * scale); i++) {
			life(&small, 8000 + i, saves, 0);
			life(&spare3, 8100 + i, saves, 0);
			life(&tiny, 8200 + i, saves, 0);
			life(&small, 8300 + i, saves, 2);
		}
	}
	if (all || strcmp(part, "bad") == 0) {
		bad_until_stop(&small, 9000);
		if (size) {
			bad_until_stop(&(region_t){ 14, 16, 40, "14x16" }, 9100);
			bad_until_stop(&radio, 9200);
		}
	}
	if (all || strcmp(part, "versions") == 0) {
		versions(&small, 10000, scale == 0 ? 30 : 60 * n);
		versions(&spare3, 11000, scale == 0 ? 30 : 60 * n);
		versions(&radio, 11500, size ? 2 * n : 1);
	}
	if (all || strcmp(part, "promise") == 0) {
		const op_t cut_ops[] = { OP_EDIT, OP_REPLACE, OP_ERASE, OP_GC, OP_LEVEL };
		for (unsigned i = 0; i < 5; i++) {
			// Collection and leveling have many more operations
			unsigned rounds = i >= 3 ? 1 : scale == 0 ? 2 : 12;
			unsigned every = scale == 0 && i >= 3 ? 7 : 1;
			promise(&small, cut_ops[i], 14000 + i, rounds * (scale == 0 ? 1 : 10 * scale), every);
			promise(&spare3, cut_ops[i], 14100 + i, rounds * (scale == 0 ? 1 : 10 * scale), every);
			if (i < 3 && size) {
				promise(&radio, cut_ops[i], 14200 + i, 12 * scale, 1);
			}
		}
	}
	if ((all || strcmp(part, "promise") == 0) && layer == &layer_tree) {
		no_free_block(&small, 14300);
		no_free_block(&spare3, 14400);
		if (size) {
			no_free_block(&radio, 14500);
		}
	}
	const op_t fault_ops[] = { OP_EDIT, OP_REPLACE, OP_ERASE, OP_GC, OP_LEVEL };
	for (unsigned i = 0; i < 5; i++) {	// collection and leveling have many more operations
		const char *name = i < 3 ? "faults1" : i == 3 ? "faults2" : "faults3";
		if (all || strncmp(part, name, strlen(part)) == 0) {
			unsigned rounds = scale == 0 ? 1 : (i < 3 ? 60 : 2) * scale;
			unsigned every = scale == 0 && i >= 3 ? 9 : 1;
			faults(&small, fault_ops[i], 15000 + i, rounds, every);
			faults(&spare3, fault_ops[i], 15100 + i, rounds, every);
			if (size && i < 4) {
				faults(&radio, fault_ops[i], 15200 + i, i == 3 ? 1 : 12 * scale, i == 3 ? 5 : 1);
			}
		}
	}
	if (all || strncmp(part, "faults2", strlen(part)) == 0) {
		// The one free block of a start takes the first seal and fails at the second: the same start tries again
		faults(&spare3, OP_GC, 20010, 1, 9);
	}
	if (all || strcmp(part, "quiet") == 0) {
		lean(&(region_t){ 7, 16, 40, "7x16" }, 12300, 12);
		lean(&(region_t){ 21, 64, 608, "21x64" }, 12301, 40);
		quiet_start(&small, 12000, 200);
		quiet_start(&spare3, 12100, 200);
		quiet_start(&radio, 12200, size ? 200 : 20);
	}
	if (layer == &layer_released && failures == 0) {
		printf("the rows show what the released layer does, they are not checked\n");
		return 0;
	}
	printf("%u runs in which a cut save showed before a settled start and then changed (known limit)\n", (unsigned)one_start);
	CHECK(scale != 0 || one_start == 0);
	printf(failures ? "%d failure(s)\n" : "all passed\n", failures);
	return failures != 0;
}
