// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/storage/decision_record.c byte by byte, on a simulated NOR flash and on drivers/flash/nand_sectors over a
// simulated NAND (docs/spec/decision-record.md 6). A power cut or a flash error at every flash call of a start, a
// prepare and a write, then a second fault in the start after it, then a sync that must succeed. More than a hundred
// faults in a row at one place, foreign bytes, a newer format, sectors that can't be read, and seeded random walks.
//
// NOR: the bits a cut write or erase was changing are weak: they read old, new or mixed, differently at each start, until
// they are written or erased again. NAND: a cut page program leaves a page that is blank, half there or fails its
// ECC, and stays that way.
//
//   decisionRecordTest [weak | full | first] [walks] [seed]
//
// full: every draw of both faults on the NAND as well (make decision-record-full); without it, one draw for each fault.
// first: stop at the first failure, for the runs with a broken rule (decisionRecordRuns.py).
// weak: a cut NAND page reads differently at each start as well. The layer below
// passes that on today: a sector of it can change between two starts. The record has to stand it
// (docs/spec/nand-sectors.md), so those runs are not part of "make test".
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "board.h"
#include "flash/nand_sectors/nand_sectors.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

void storage_lock(void) {}
void storage_unlock(void) {}
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	return ~nand_sectors_crc(~crc, buf, len);
}

static uint32_t rng;
static uint32_t rnd(uint32_t n)
{
	rng = rng * 1103515245u + 12345u;
	return (rng >> 8) % n;
}

#define SECTORS	4u			// the record is the middle two; the others must never change
#define BASE	STORAGE_SECTOR
#define AT_NOTE	256u
#define SIZE	(SECTORS * STORAGE_SECTOR)

typedef enum { DRAW_OLD, DRAW_NEW, DRAW_MIX, DRAWS } draw_t;
static bool on_nand, weak_pages, full, first;
static bool off;			// no power
static bool unreadable[SECTORS];

// --- NOR ---

static uint8_t nor[SIZE], nor_old[SIZE], nor_new[SIZE], nor_weak[SIZE];

static void nor_draw(uint32_t i, draw_t how)
{
	uint8_t v = how == DRAW_OLD ? nor_old[i] : how == DRAW_NEW ? nor_new[i] : (uint8_t)rnd(256);
	nor[i] = (uint8_t)((nor[i] & ~nor_weak[i]) | (v & nor_weak[i]));
}

static void nor_write(uint32_t a, const uint8_t *p, uint32_t n, bool cut)
{
	for (uint32_t i = a; i < a + n; i++, p++) {
		uint8_t clear = (uint8_t)~*p, was = nor[i];
		if (cut) {
			uint8_t moving = clear & (was | nor_weak[i]);
			nor_old[i] = was;
			nor_new[i] = was & *p;
			nor_weak[i] |= moving;
		} else {
			nor[i] &= *p;
			nor_weak[i] &= *p;
		}
	}
}

static void nor_erase(uint32_t a, bool cut)
{
	for (uint32_t i = a; i < a + STORAGE_SECTOR; i++) {
		nor_old[i] = nor[i];
		nor_new[i] = 0xFF;
		nor_weak[i] = cut ? 0xFF : 0;
		nor[i] = cut ? nor[i] : 0xFF;
	}
}

// --- NAND ---

#define BLOCKS	8u
#define PPB	8u
#define PAGES	(BLOCKS * PPB)
#define RAW	(NAND_SECTORS_PAGE + 64u)
static struct {
	uint8_t data[PAGES][RAW], full[PAGES][RAW];	// full: what a cut program was to write
	bool ecc[PAGES], weak[PAGES];
	uint32_t cut_in;				// the operation that is torn, 0: none
} nand;

static void page_draw(uint32_t p, draw_t how)
{
	unsigned k = how == DRAW_OLD ? 0 : how == DRAW_NEW ? 1 : 2 + rnd(2);
	memcpy(nand.data[p], nand.full[p], RAW);
	if (k == 0) {
		memset(nand.data[p], 0xFF, RAW);
	} else if (k == 3) {				// the spare area made it, half of the data didn't
		memset(nand.data[p] + NAND_SECTORS_PAGE / 2u, 0xFF, NAND_SECTORS_PAGE / 2u);
	}
	nand.ecc[p] = k == 2;
}

static bool torn(void)
{
	return nand.cut_in != 0 && --nand.cut_in == 0;
}

static bool page_read(void *ctx, uint32_t page, uint16_t column, void *buf, uint32_t len)
{
	(void)ctx;
	if (off || nand.ecc[page]) {
		return false;
	}
	memcpy(buf, &nand.data[page][column], len);
	return true;
}

static nand_result_t page_program(void *ctx, uint32_t page, uint32_t src, const nand_chunk_t *chunks, unsigned n)
{
	uint8_t *b = nand.full[page];
	(void)ctx;
	if (off) {
		return NAND_ERROR;
	}
	if (src == NAND_SECTORS_NO_PAGE) {
		memset(b, 0xFF, RAW);
	} else {
		memmove(b, nand.data[src], RAW);
	}
	for (unsigned i = 0; i < n; i++) {
		memcpy(b + chunks[i].column, chunks[i].data, chunks[i].len);
	}
	if (torn()) {
		off = true;
		nand.weak[page] = weak_pages;
		page_draw(page, (draw_t)rnd(DRAWS));
		return NAND_ERROR;
	}
	memcpy(nand.data[page], b, RAW);
	return NAND_OK;
}

static nand_result_t block_erase(void *ctx, uint16_t block)
{
	(void)ctx;
	if (off) {
		return NAND_ERROR;
	}
	bool cut = torn();
	for (uint32_t p = block * PPB; p < (block + 1u) * PPB; p++) {
		if (!cut || rnd(2)) {
			memset(nand.data[p], 0xFF, RAW);
			nand.ecc[p] = nand.weak[p] = false;
		}
	}
	off = cut;
	return cut ? NAND_ERROR : NAND_OK;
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
static nand_sectors_t ns = { .dev = &dev, .sectors = SECTORS, .map = ns_map, .live = ns_live, .flags = ns_flags,
			     .order = ns_order };

// --- What the record sees: calls that can be cut or fail ---

typedef enum { CUT, ERROR } fault_t;
static uint32_t calls, fault_at;	// the call the fault hits, 0: none
static fault_t fault;
static uint32_t erase_cut;		// a sector whose erase was cut, 0: none

static bool hit(void)
{
	calls++;
	return fault_at != 0 && calls == fault_at;
}

static bool flash_read(uint32_t a, void *buf, uint32_t n)
{
	if (hit()) {
		off = fault == CUT;
		return false;
	}
	if (off || unreadable[a / STORAGE_SECTOR]) {
		return false;
	}
	if (on_nand) {
		return nand_sectors_read(&ns, a, buf, n);
	}
	memcpy(buf, &nor[a], n);
	return true;
}

static bool flash_change(uint32_t a, const void *buf, uint32_t n)	// buf NULL: erase
{
	bool now = hit() && !off, cut = now && fault == CUT, ok;
	uint32_t sector = a / STORAGE_SECTOR;

	if (off || (on_nand && buf != NULL && unreadable[sector])) {
		return false;
	}
	if (now && rnd(3) == 0) {				// before anything happened
		off = cut;
		return false;
	}
	if (on_nand) {
		nand.cut_in = cut ? 1u + rnd(2) : 0;
		ok = buf ? nand_sectors_write(&ns, a, buf, n) : nand_sectors_erase(&ns, a);
		nand.cut_in = 0;
		erase_cut = off && buf == NULL ? sector : 0;
		unreadable[sector] = unreadable[sector] && !(ok && buf == NULL);
		off = off || cut;
		return ok && !now;
	}
	if (buf != NULL) {
		nor_write(a, buf, n, now);
	} else {
		nor_erase(a, now);
		unreadable[sector] = false;
	}
	off = cut;
	for (uint32_t i = a; now && !cut && i < a + (buf ? n : STORAGE_SECTOR); i++) {
		nor_draw(i, DRAW_MIX);
	}
	return !now;
}

static bool flash_write(uint32_t a, const void *buf, uint32_t n) { return flash_change(a, buf, n); }
static bool flash_erase(uint32_t a) { return flash_change(a, NULL, 0); }
static hal_flash_t flash = { .erase_size = STORAGE_SECTOR, .size = SIZE, .read = flash_read, .write = flash_write,
			     .erase = flash_erase };
const board_t board = { .flash = &flash };

// --- The radio, and what it may answer ---

static decision_t rec;
static struct {
	uint8_t may[8];			// the identities the next start may answer, 0: none yet
	unsigned n;
	bool doubt;			// a sector was unreadable, or a step word may be full: "cannot tell" is allowed
	uint8_t next;			// the identity of the next sync
} radio;
static unsigned long runs, faults;
static const char *what = "";
static char where[160];

static bool fail(const char *why)
{
	faults++;
	if (faults <= 5 && !weak_pages) {
		printf("FAIL %s, %s: %s (%s)\n", on_nand ? "NAND" : "NOR", what, why, where);
	}
	if (first) {
		exit(1);
	}
	return false;
}

static void arm(uint32_t at, fault_t how)
{
	calls = 0;
	fault_at = at;
	fault = how;
}

// Weak pages: how often a sector of the record reads differently at a second start with nothing written between, and how
// often it then has no content or can't be read. This shows that the runs do meet the layer's gap
static unsigned long flickers, lost;

static void look(uint32_t crc[2], bool blank[2])
{
	static uint8_t b[STORAGE_SECTOR];
	for (uint32_t u = 0; u < 2; u++) {
		bool got = nand_sectors_read(&ns, BASE + u * STORAGE_SECTOR, b, sizeof(b));
		crc[u] = got ? storage_crc32(0, b, sizeof(b)) : 0;
		blank[u] = !got || (b[0] == 0xFF && b[AT_NOTE] == 0xFF);
	}
}

static bool layer_on(draw_t how)
{
	for (uint32_t p = 0; p < PAGES; p++) {
		if (nand.weak[p]) {
			page_draw(p, how == DRAW_MIX ? (draw_t)rnd(DRAWS) : how);
		}
	}
	return nand_sectors_mount(&ns);
}

static bool power_on(draw_t how)
{
	off = false;
	fault_at = 0;
	for (uint32_t i = 0; !on_nand && i < SIZE; i++) {
		if (nor_weak[i]) {
			nor_draw(i, how);
		}
	}
	if (on_nand) {
		uint32_t was[2], is[2];
		bool none[2], now[2];
		if (weak_pages && layer_on(DRAW_MIX)) {
			look(was, none);
		}
		if (!layer_on(how)) {
			return fail("the layer does not mount");
		}
		if (weak_pages) {
			look(is, now);
			for (unsigned u = 0; u < 2; u++) {
				flickers += is[u] != was[u];
				lost += is[u] != was[u] && now[u] && !none[u];
			}
		}
		if (erase_cut != 0) {			// the sector is the old one, still unreadable, or blank
			uint8_t b[64];
			nand_sectors_read(&ns, erase_cut * STORAGE_SECTOR, b, sizeof(b));
			unreadable[erase_cut] = unreadable[erase_cut] && b[0] != 0xFF;
			erase_cut = 0;
		}
	}
	return true;
}

// The answer is one the radio may give. clean: no fault hit since the start began
static bool check(bool clean)
{
	static const uint8_t none[DECISION_ID_LEN];
	uint8_t id = rec.id[0];

	switch (rec.state) {
	case DECISION_NEWER:
		return fail("newer format from nowhere");
	case DECISION_UNKNOWN:
		return !clean || radio.doubt || fail("cannot tell after nothing but power cuts");
	case DECISION_NONE:
		id = 0;
		if (memcmp(rec.id, none, sizeof(none)) != 0) {
			return fail("an identity without a decision");
		}
		break;
	default:
		if (rec.answer != (uint8_t)(id ^ 0x5A) || rec.id[DECISION_ID_LEN - 1u] != id) {
			return fail("not an answer anyone wrote");
		}
		break;
	}
	for (unsigned i = 0; i < radio.n; i++) {
		if (radio.may[i] == id) {
			radio.may[0] = id;
			radio.n = 1;
			return true;
		}
	}
	return fail("the answer went back or changed");
}

// One start with a fault at one of its calls (0: none). *fired: the fault came
static bool start(draw_t how, uint32_t at, fault_t kind, bool *fired)
{
	if (!power_on(how)) {
		return false;
	}
	arm(at, kind);
	decision_start(&rec, BASE);
	bool f = at != 0 && calls >= at;
	fault_at = 0;
	if (fired != NULL) {
		*fired = f;
	}
	return off || check(!f);
}

// One sync with a fault at one of its calls (0: none). A fault comes in decision_prepare or decision_write
static bool sync(uint32_t at, fault_t kind, bool *fired)
{
	uint8_t id[DECISION_ID_LEN];
	bool both = unreadable[1] && unreadable[2];

	// A recovery says "cannot be trusted" until it is done, also when an error that is gone now made it necessary
	radio.doubt = radio.doubt || rec.state == DECISION_UNKNOWN;
	radio.next = (uint8_t)(radio.next % 250u + 1u);
	memset(id, radio.next, sizeof(id));
	arm(at, kind);
	bool ok = decision_prepare(&rec);
	if (ok) {
		if (radio.n == sizeof(radio.may)) {
			memmove(radio.may, radio.may + 1, --radio.n);
		}
		radio.may[radio.n++] = radio.next;
		ok = decision_write(&rec, (uint8_t)(radio.next ^ 0x5A), id);
	}
	bool f = at != 0 && calls >= at;
	fault_at = 0;
	if (fired != NULL) {
		*fired = f;
	}
	if (ok) {				// whatever happened, done is done
		radio.may[0] = radio.next;
		radio.n = 1;
		radio.doubt = false;
	}
	if (ok && !off && (rec.state != DECISION_MADE || rec.id[0] != radio.next)) {
		return fail("done, but not the answer");
	}
	if (!ok && !f && !both) {
		return fail("no way to recover");
	}
	if (!ok && !off && rec.failed && (decision_prepare(&rec) || decision_write(&rec, 1, id))) {
		return fail("goes on after a flash error");
	}
	return true;
}

// Whatever happened before: the next sync succeeds and stays
static bool ends_well(void)
{
	if (!start(DRAW_MIX, 0, CUT, NULL) || !sync(0, CUT, NULL)) {
		return false;
	}
	for (unsigned i = 0; i < DRAWS; i++) {
		if (!start((draw_t)i, 0, CUT, NULL)) {
			return false;
		}
	}
	for (uint32_t i = 0; i < 64u; i++) {		// the sectors next to the record
		uint8_t b[2];
		if (on_nand) {
			nand_sectors_read(&ns, i * 64u, &b[0], 1);
			nand_sectors_read(&ns, 3u * STORAGE_SECTOR + i * 64u, &b[1], 1);
		} else {
			b[0] = nor[i * 64u];
			b[1] = nor[3u * STORAGE_SECTOR + i * 64u];
		}
		if (b[0] != 0xA5 || b[1] != 0xA5) {
			return fail("a sector next to the record changed");
		}
	}
	return true;
}

// --- Where a run begins ---

typedef enum { EMPTY, FOREIGN, DECIDED, DECIDED2, LOST0, LOST1, LOST_FIRST, LOST_BOTH, SCENES } scene_t;
static const char *const scene_name[] = { "blank", "foreign bytes", "one decision", "two decisions",
					  "answer's sector unreadable", "other sector unreadable",
					  "unreadable, never decided", "both sectors unreadable" };

static bool raw_write(uint32_t a, const void *p, uint32_t n)
{
	fault_at = 0;
	return flash_change(a, p, n);
}

static void make_scene(scene_t k)
{
	static uint8_t b[STORAGE_SECTOR];

	off = false;
	fault_at = erase_cut = 0;
	memset(unreadable, 0, sizeof(unreadable));
	memset(&radio, 0, sizeof(radio));
	radio.n = 1;
	if (on_nand) {
		memset(&nand, 0, sizeof(nand));
		memset(nand.data, 0xFF, sizeof(nand.data));
		nand_sectors_mount(&ns);
	} else {
		memset(nor, 0xFF, sizeof(nor));
		memset(nor_weak, 0, sizeof(nor_weak));
	}
	memset(b, 0xA5, sizeof(b));
	raw_write(0, b, sizeof(b));
	raw_write(3u * STORAGE_SECTOR, b, sizeof(b));
	if (k == FOREIGN) {
		for (uint32_t i = 0; i < sizeof(b); i++) {
			b[i] = (uint8_t)rnd(256);
		}
		raw_write(BASE, b, sizeof(b));
		memset(b, 0, sizeof(b));
		raw_write(BASE + STORAGE_SECTOR, b, sizeof(b));
	}
	start(DRAW_OLD, 0, CUT, NULL);
	for (unsigned i = 0; i < (k == DECIDED || k == LOST_BOTH ? 1u : k == DECIDED2 || k == LOST0 || k == LOST1 ? 2u : 0u); i++) {
		sync(0, CUT, NULL);
	}
	if (k >= LOST0) {
		radio.doubt = true;
		unreadable[1] = k == LOST_BOTH || (k == LOST0 ? rec.live == 0 : k == LOST1 ? rec.live == 1 : true);
		unreadable[2] = k == LOST_BOTH || (k != LOST_FIRST && !unreadable[1]);
	}
	start(DRAW_OLD, 0, CUT, NULL);
}

static void scene(scene_t k)			// made once, then copied
{
	static struct {
		bool made;
		uint8_t nor[SIZE], live[BLOCKS], flags[BLOCKS];
		__typeof__(nand) nand;
		uint16_t map[SECTORS];
		uint32_t order[BLOCKS];
		nand_sectors_t ns;
		bool unreadable[SECTORS];
		__typeof__(radio) radio;
		decision_t rec;
	} kept[2][SCENES], *c;

	c = &kept[on_nand][k];
	runs++;
	what = scene_name[k];
	if (!c->made) {
		make_scene(k);
		c->made = true;
		memcpy(c->nor, nor, sizeof(nor));
		c->nand = nand;
		memcpy(c->live, ns_live, sizeof(ns_live));
		memcpy(c->flags, ns_flags, sizeof(ns_flags));
		memcpy(c->map, ns_map, sizeof(ns_map));
		memcpy(c->order, ns_order, sizeof(ns_order));
		c->ns = ns;
		memcpy(c->unreadable, unreadable, sizeof(unreadable));
		c->radio = radio;
		c->rec = rec;
		return;
	}
	off = false;
	fault_at = erase_cut = 0;
	if (on_nand) {
		nand = c->nand;
		memcpy(ns_live, c->live, sizeof(ns_live));
		memcpy(ns_flags, c->flags, sizeof(ns_flags));
		memcpy(ns_map, c->map, sizeof(ns_map));
		memcpy(ns_order, c->order, sizeof(ns_order));
		ns = c->ns;
	} else {
		memcpy(nor, c->nor, sizeof(nor));
		memset(nor_weak, 0, sizeof(nor_weak));
	}
	memcpy(unreadable, c->unreadable, sizeof(unreadable));
	radio = c->radio;
	rec = c->rec;
}

// --- The runs ---

static void every_fault(void)			// two faults, everywhere
{
	for (scene_t k = 0; k < SCENES; k++) {
		if (k == LOST_BOTH) {
			continue;
		}
		const bool all = full || weak_pages || !on_nand;
		for (unsigned m = 0; m < 4u * (all ? DRAWS * DRAWS : 1u); m++) {
			fault_t f1 = (fault_t)(m & 1u), f2 = (fault_t)(m >> 1 & 1u);
			draw_t d1 = (draw_t)(m / 4u % DRAWS), d2 = (draw_t)(m / 4u / DRAWS);
			bool one = true;
			for (uint32_t at = 1; one; at++) {
				bool two = true;
				for (uint32_t then = 1; two; then++) {
					scene(k);
					if (!all) {
						d1 = (draw_t)rnd(DRAWS);
						d2 = (draw_t)rnd(DRAWS);
					}
					snprintf(where, sizeof(where), "call %u %s, then call %u %s, draws %u %u", (unsigned)at,
						 f1 == CUT ? "cut" : "fails", (unsigned)then, f2 == CUT ? "cut" : "fails", d1, d2);
					if (!sync(at, f1, &one) || !start(d1, then, f2, &two) || !start(d2, 0, CUT, NULL) ||
					    !ends_well()) {
						break;
					}
				}
			}
		}
	}
}

static void one_place(void)			// the same fault again and again: the step and note words fill up
{
	for (scene_t k = 0; k < SCENES; k++) {
		if (k == LOST_BOTH) {
			continue;
		}
		for (uint32_t at = 1; at < 40u; at++) {
			for (unsigned d = on_nand && !full ? DRAW_MIX : DRAW_OLD; d < DRAWS; d++) {
				bool ok = true, fired;
				scene(k);
				snprintf(where, sizeof(where), "120 syncs cut at call %u, draw %u", (unsigned)at, d);
				for (unsigned i = 0; ok && i < 120u; i++) {
					ok = sync(at, CUT, &fired) && start((draw_t)d, 0, CUT, NULL);
				}
				// Then the sector that answers goes bad: the note has to find room once more
				if (ok && ends_well()) {
					unreadable[1u + rec.live] = radio.doubt = true;
					ends_well();
				}
			}
		}
	}
	for (uint32_t at = 2; at < 100u; at++) {
		for (uint32_t then = 1; then < 24u; then += on_nand && !full ? 5u : 1u) {
			bool ok = true;
			scene(at & 1u ? DECIDED : DECIDED2);
			snprintf(where, sizeof(where), "a sync cut at call %u, then 100 starts cut at call %u", (unsigned)at / 2u,
				 (unsigned)then);
			ok = sync(at / 2u, CUT, NULL);
			radio.doubt = true;		// after some 30 the step word is full
			for (unsigned i = 0; ok && i < 100u; i++) {
				ok = start((draw_t)rnd(DRAWS), then, CUT, NULL);
			}
			// Such an entry can stay "cannot tell". A sync ends that for good: no doubt after it
			ok = ok && ends_well();
		}
	}
}

static void both_unreadable(void)
{
	scene(LOST_BOTH);
	snprintf(where, sizeof(where), "both sectors");
	if (rec.state != DECISION_UNKNOWN || decision_prepare(&rec)) {
		fail("goes on without either sector");
	}
}

static void refusals(void)			// no write without a prepare, one write for each
{
	const uint8_t id[DECISION_ID_LEN] = { 1 };
	scene(DECIDED);
	snprintf(where, sizeof(where), "order of the calls");
	if (decision_write(&rec, 1, id)) {
		fail("writes without a prepare");
	}
	sync(0, CUT, NULL);
	if (decision_write(&rec, 1, id)) {
		fail("writes twice for one prepare");
	}
	ends_well();
}

static void equal_numbers(void)			// never written, so never a guess. A sync ends it
{
	static uint8_t b[STORAGE_SECTOR];
	scene(DECIDED2);
	snprintf(where, sizeof(where), "equal numbers");
	flash_read(BASE + rec.live * STORAGE_SECTOR, b, sizeof(b));
	raw_write(BASE + (1u - rec.live) * STORAGE_SECTOR, NULL, 0);
	raw_write(BASE + (1u - rec.live) * STORAGE_SECTOR, b, sizeof(b));
	radio.doubt = true;
	start(DRAW_OLD, 0, CUT, NULL);
	if (rec.state != DECISION_UNKNOWN) {
		fail("picks one of two equal numbers");
	}
	ends_well();
}

static void newer_format(void)			// not a byte changes, whatever is in the other sector
{
	static uint8_t before[2u * STORAGE_SECTOR], after[2u * STORAGE_SECTOR];

	for (unsigned u = 0; u < 2; u++) {
		for (uint32_t at = 0; at < 60u; at++) {		// what a sync cut there left in the other sector
			uint8_t b[32] = { 'C', 'F', 'D', 'C', 2 };
			uint32_t crc = storage_crc32(0, b, 28);
			for (unsigned i = 0; i < 4; i++) {
				b[28 + i] = (uint8_t)(crc >> (8u * i));
			}
			scene(DECIDED2);
			snprintf(where, sizeof(where), "newer format in sector %u", u);
			sync(at, CUT, NULL);
			power_on(DRAW_NEW);
			flash_change(BASE + u * STORAGE_SECTOR, NULL, 0);
			raw_write(BASE + u * STORAGE_SECTOR, b, sizeof(b));
			flash_read(BASE, before, STORAGE_SECTOR);
			flash_read(BASE + STORAGE_SECTOR, before + STORAGE_SECTOR, STORAGE_SECTOR);
			decision_start(&rec, BASE);
			bool wrote = rec.state != DECISION_NEWER || decision_prepare(&rec) || decision_write(&rec, 1, b);
			flash_read(BASE, after, STORAGE_SECTOR);
			flash_read(BASE + STORAGE_SECTOR, after + STORAGE_SECTOR, STORAGE_SECTOR);
			if (wrote || memcmp(before, after, sizeof(before)) != 0) {
				fail("a newer format is not left alone");
			}
		}
	}
}

static void walks(unsigned n)			// anything after anything, seeded
{
	for (unsigned w = 0; w < n; w++) {
		bool ok = true;
		uint32_t seed = rng;
		scene((scene_t)rnd(LOST_BOTH));
		snprintf(where, sizeof(where), "walk %u, seed %u", w, (unsigned)seed);
		for (unsigned i = 0; ok && i < 40u; i++) {
			if (rnd(12) == 0 && !unreadable[1] && !unreadable[2]) {
				unreadable[1u + rnd(2)] = radio.doubt = true;
			}
			ok = start((draw_t)rnd(DRAWS), rnd(3) ? 0 : 1u + rnd(20), (fault_t)rnd(2), NULL);
			if (ok && !off && rnd(4) != 0) {
				ok = sync(rnd(4) ? 1u + rnd(40) : 0, (fault_t)rnd(2), NULL);
			}
		}
		if (ok) {
			ends_well();
		}
	}
}

int main(int argc, char **argv)
{
	int arg = 1;
	weak_pages = argc > arg && strcmp(argv[arg], "weak") == 0;
	full = argc > arg && strcmp(argv[arg], "full") == 0;
	first = argc > arg && strcmp(argv[arg], "first") == 0;
	arg += weak_pages || full || first;
	unsigned n = argc > arg ? (unsigned)strtoul(argv[arg], NULL, 0) : 1000u;
	uint32_t seed = argc > arg + 1 ? (uint32_t)strtoul(argv[arg + 1], NULL, 0) : 20261224u;
	unsigned long all = 0;

	for (unsigned k = weak_pages; k < 2; k++) {
		clock_t from = clock();
		on_nand = k == 1;
		rng = seed;
		runs = faults = 0;
		every_fault();
		one_place();
		both_unreadable();
		refusals();
		equal_numbers();
		newer_format();
		walks(n);
		printf("decisionRecordTest: %s%s: %lu runs, %lu failed, %.0f s\n", on_nand ? "NAND" : "NOR",
		       weak_pages ? ", weak pages" : "", runs, faults,
		       (double)(clock() - from) / CLOCKS_PER_SEC);
		if (weak_pages) {
			printf("  a sector read differently at the next start %lu times, %lu of them blank or unreadable\n", flickers,
			       lost);
		}
		all += faults;
	}
	return all ? 1 : 0;
}
