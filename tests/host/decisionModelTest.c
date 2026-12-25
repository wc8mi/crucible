// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/storage/decision_record.c against a model of the flash (docs/spec/decision-record.md 7). The model knows the three
// functions of the record, the format of a newer entry, and how a sector looks at one of the limits. It keeps what the flash
// may show, and which results the next start may give. A result that a start gave without a flash error is the only one
// allowed from then on, until something is written.
//
//   decisionModelTest lives <nor|nand> <lives> <seed>
//	random lives of 2 to 9 stages of cuts and errors, up to 35 times the same one, then syncs that must work
//   decisionModelTest faults <nor|nand> <faults> <clean> <blank|foreign|zeros|answer|unknown> <part> <parts>
//	every place for up to <faults> faults, with up to <clean> rounds without a fault after each. The part splits the
//	work by the flash content after the first fault. answer, unknown: the list of one sector is full, and its last
//	entry that counts is an answer or "cannot tell"
//
// NOR: a cut write leaves each byte old or new, a cut erase leaves anything between the old content and blank. A byte may
// show another one at each start until it is written or erased to the end. NAND: a cut one leaves the whole sector old or
// new. The layer below fixes which before the record's start, except at a start where it could not, or after a save of its
// own that failed: then the sector may change again later, and nothing can be written until the next start.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

#define SECTOR		STORAGE_SECTOR
#define GROUPS		7u	// cut operations on a NOR sector whose bytes are still open. A bit each in nor_t.erases
#define CONTENTS	5u	// contents a NAND sector may show
#define TOP_ANSWER	6u
enum { RESULT_NONE, RESULT_UNKNOWN = 7, RESULT_NEWER };		// 1 to TOP_ANSWER: an answer
// The layout, to see that a limit is really reached (docs/spec/decision-record.md 5)
#define SLOT		128u
#define AT_SEAL		32u
#define AT_STEP		64u
#define STEPS		64u

typedef struct {
	uint8_t high[SECTOR], low[SECTOR];	// the two contents. The same: certain
	uint8_t group[SECTOR];			// the cut operation that left the byte open, 0: certain
	uint8_t groups, erases;			// how many, and a bit for each that was an erase
} nor_t;
typedef struct {
	uint8_t contents, content[CONTENTS][SECTOR];
} nand_t;
typedef struct {
	union { nor_t nor; nand_t nand; } sector[2];
	struct {
		uint16_t allowed;		// a bit for each result the next start may give
		uint8_t last;			// the last answer written
		uint8_t clean, faults;		// rounds since the last fault, and faults so far (every place)
		uint8_t newer;			// the sector with a newer format, from 1
	} c;
} world_t;

// The fault of one round. UNSETTLES: NAND, a change that worked or not, and the layer can't be relied on until the next
// start. LIE: a write or erase that reports success and did nothing
typedef enum { NO_FAULT, CUT, CHANGE_ERROR, READ_ERROR, UNSETTLES, LIE } fault_t;
// How a sector is unreadable: at the start only, all the time, all the time and it takes no writes. Or only the last
typedef enum { BAD_START, BAD_READ, BAD_ALL, BAD_WRITE } bad_t;
static struct {
	fault_t fault;
	long at;			// the n-th read or change, from 0. Below 0: the n-th erase
	int land;			// what a write that failed shows
	int sector;			// the bad one, 2: both, -1: none
	bad_t bad;
	long erase_cut;			// this erase is cut as well, -1: none
	bool unsettled;			// NAND: the layer could not finish its start step, or a save failed since
} plan;

static world_t w;
static bool nand;
static uint8_t pick[2][GROUPS + 1u];	// what this start shows of each cut operation: 0 high, 1 low, else a mix
static unsigned shown[2];		// and of a NAND sector
static uint32_t mix_seed;
static bool starting, off, hit, saw_newer;
static long reads, changes, erases, wrote;	// of this round. wrote: that changed something
static const char *reason;
static unsigned long limit_1, limit_2;		// how often a limit was reached
static jmp_buf stop;

static char trace[60000];
static int trace_len;
#define NOTE(...)	do { \
		if (trace_len > 59000) { \
			memmove(trace, trace + 30000, (size_t)trace_len - 29999u); \
			trace_len -= 30000; \
		} \
		trace_len += snprintf(trace + trace_len, 900, __VA_ARGS__); \
	} while (0)

static void fail(const char *why)
{
	reason = why;
	longjmp(stop, 1);
}

static uint32_t mix(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7FEB352Du;
	x ^= x >> 15;
	x *= 0x846CA68Bu;
	return x ^ (x >> 16);
}

void storage_lock(void) {}
void storage_unlock(void) {}
static uint8_t buffer[SECTOR];
uint8_t *storage_buffer_acquire(void) { return buffer; }
void storage_buffer_release(void) {}
uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	static uint32_t table[256];
	const uint8_t *p = buf;
	for (uint32_t i = 1; table[255] == 0 && i < 256; i++) {	// table[0] is 0
		uint32_t c = i;
		for (unsigned k = 0; k < 8; k++) {
			c = (c >> 1) ^ (c & 1u ? 0xEDB88320u : 0);
		}
		table[i] = c;
	}
	crc = ~crc;
	while (len--) {
		crc = table[(crc ^ *p++) & 255u] ^ (crc >> 8);
	}
	return ~crc;
}

// --- The flash ---

static uint8_t nor_byte(int u, uint32_t i)
{
	const nor_t *o = &w.sector[u].nor;
	unsigned g = o->group[i], m = pick[u][g];

	if (g == 0 || m == 0) {
		return o->high[i];
	}
	if (m == 1) {
		return o->low[i];
	}
	if (o->erases >> g & 1u) {
		// A cut erase in every 32 bytes: old, blank or mixed. Marks after a body are drawn byte by byte
		uint32_t r = mix(mix_seed + m * 977u + (i >> 5) * 31u);
		if ((i & 127u) < 32u && r % 3u < 2u) {
			return r % 3u ? o->high[i] : o->low[i];
		}
		return mix(r + i) & 1u ? o->high[i] : o->low[i];
	}
	return mix(mix_seed + m * 77u + i) & 1u ? o->high[i] : o->low[i];
}

static bool unreadable(int u)
{
	return plan.bad != BAD_WRITE && (plan.sector == u || plan.sector == 2) && (plan.bad != BAD_START || starting);
}

static bool flash_read(uint32_t a, void *buf, uint32_t n)
{
	int u = (int)(a / SECTOR);
	uint8_t *b = buf;

	a %= SECTOR;
	if (u > 1 || a + n > SECTOR) {
		fail("reads outside its sectors");
	}
	if (off) {
		return false;
	}
	long k = reads++;
	if (unreadable(u)) {
		return false;
	}
	if (plan.fault == READ_ERROR && k == plan.at) {
		hit = true;
		return false;
	}
	for (uint32_t i = 0; i < n; i++) {
		b[i] = nand ? w.sector[u].nand.content[shown[u]][a + i] : nor_byte(u, a + i);
	}
	if (w.c.newer != 0 && u == w.c.newer - 1 && a == 0 && n >= 32 && memcmp(b, "CFDC\2", 5) == 0) {
		saw_newer = true;
	}
	return true;
}

typedef enum { DONE, IS_CUT, ERROR_OLD, ERROR_NEW, NOTHING } landing_t;

static landing_t landing(int u, bool erase)	// of the next change of this sector
{
	long k = changes++;

	wrote++;
	if (saw_newer && u == w.c.newer - 1) {
		fail("changes a newer format");
	}
	if (erase && plan.erase_cut >= 0 && erases == plan.erase_cut) {
		erases++;
		hit = true;
		return IS_CUT;
	}
	if (plan.at < 0) {
		k = erase ? -1 - erases : 1;
	}
	erases += erase;
	if (k != plan.at || plan.fault == NO_FAULT || plan.fault == READ_ERROR) {
		return DONE;
	}
	hit = true;
	if (plan.fault == UNSETTLES) {
		plan.unsettled = true;
		return plan.land == 2 ? DONE : plan.land ? ERROR_NEW : ERROR_OLD;
	}
	return plan.fault == CUT ? IS_CUT : plan.fault == LIE ? NOTHING : plan.land & 1 ? ERROR_NEW : ERROR_OLD;
}

static bool nand_put(int u, const uint8_t *data, landing_t how)
{
	nand_t *s = &w.sector[u].nand;

	if (how == DONE) {
		memmove(s->content[0], data, SECTOR);
		s->contents = 1;
		shown[u] = 0;
	}
	if (how == DONE || how == NOTHING) {
		return true;
	}
	if (s->contents == CONTENTS) {		// drop the one in the middle, keep the first and the latest
		memmove(s->content[1], s->content[2], (CONTENTS - 2u) * SECTOR);
		s->contents--;
		shown[u] -= shown[u] > 1;
	}
	memcpy(s->content[s->contents++], data, SECTOR);
	if (how == ERROR_NEW) {
		shown[u] = s->contents - 1u;
	}
	off = how == IS_CUT;
	return false;
}

static unsigned nor_open(int u, landing_t how, bool erase)	// a group for the bytes this change leaves open
{
	nor_t *o = &w.sector[u].nor;

	o->groups += o->groups < GROUPS;
	o->erases = (uint8_t)((o->erases & ~(1u << o->groups)) | (erase ? 1u << o->groups : 0));
	pick[u][o->groups] = how == IS_CUT ? 0 : (uint8_t)(plan.land % 3);
	return o->groups;
}

static bool flash_write(uint32_t a, const void *buf, uint32_t n)
{
	int u = (int)(a / SECTOR);
	const uint8_t *b = buf;

	a %= SECTOR;
	if (u > 1 || a + n > SECTOR) {
		fail("writes outside its sectors");
	}
	if (off || plan.unsettled || (plan.bad == BAD_WRITE && plan.sector == u)) {
		return false;
	}
	NOTE(" w%d:%u,%u", u, (unsigned)a, (unsigned)n);
	if (nand) {
		static uint8_t t[SECTOR];
		bool same = true;
		if (unreadable(u)) {
			return false;
		}
		memcpy(t, w.sector[u].nand.content[shown[u]], SECTOR);
		for (uint32_t i = 0; i < n; i++) {
			same = same && (t[a + i] & b[i]) == t[a + i];
			t[a + i] &= b[i];
		}
		return same || nand_put(u, t, landing(u, false));	// the same: the layer writes nothing
	}
	if (unreadable(u) && plan.bad == BAD_ALL) {
		return false;
	}
	nor_t *o = &w.sector[u].nor;
	landing_t how = landing(u, false);
	unsigned g = how == DONE || how == NOTHING ? 0 : nor_open(u, how, false);
	for (uint32_t i = a; how != NOTHING && i < a + n; i++, b++) {
		o->low[i] &= *b;
		o->high[i] &= g ? 0xFF : *b;
		o->group[i] = o->high[i] == o->low[i] ? 0 : g ? (uint8_t)g : o->group[i];
	}
	off = how == IS_CUT;
	return g == 0;
}

static bool flash_erase(uint32_t a)
{
	int u = (int)(a / SECTOR);
	bool ok;

	if (u > 1 || a % SECTOR != 0) {
		fail("erases outside its sectors");
	}
	if (off || plan.unsettled) {
		return false;
	}
	NOTE(" E%d", u);
	if (nand) {
		static uint8_t t[SECTOR];
		memset(t, 0xFF, SECTOR);
		if (!unreadable(u) && memcmp(t, w.sector[u].nand.content[shown[u]], SECTOR) == 0) {
			return true;
		}
		landing_t how = landing(u, true);
		ok = nand_put(u, t, how);
		plan.sector = how == DONE && plan.sector == u ? -1 : plan.sector;
		return ok;
	}
	nor_t *o = &w.sector[u].nor;
	landing_t how = landing(u, true);
	unsigned g = how == DONE || how == NOTHING ? 0 : nor_open(u, how, true);
	if (how == DONE) {
		memset(o->high, 0xFF, SECTOR);
		memset(o->low, 0xFF, SECTOR);
		memset(o->group, 0, SECTOR);
		o->groups = o->erases = 0;
		plan.sector = plan.sector == u ? -1 : plan.sector;
	}
	for (uint32_t i = 0; g != 0 && i < SECTOR; i++) {
		if (o->low[i] != 0xFF) {
			o->high[i] = 0xFF;
			o->group[i] = (uint8_t)g;
		}
	}
	off = how == IS_CUT;
	return g == 0;
}

static bool flash_replace(uint32_t a, const void *data)
{
	int u = (int)(a / SECTOR);

	if (off || plan.unsettled) {
		return false;
	}
	NOTE(" R%d", u);
	bool ok = nand_put(u, data, landing(u, false));
	plan.sector = ok && plan.sector == u ? -1 : plan.sector;
	return ok;
}

static bool flash_settled(void) { return !plan.unsettled; }

static hal_flash_t flash = { .erase_size = SECTOR, .size = 2u * SECTOR, .read = flash_read, .write = flash_write,
			     .erase = flash_erase };
const board_t board = { .flash = &flash };

// Drop the groups that no byte has any more, and number the others by place, so that equal contents compare equal
static void tidy(void)
{
	for (int u = 0; !nand && u < 2; u++) {
		nor_t *o = &w.sector[u].nor;
		uint8_t to[GROUPS + 1u] = { 0 }, n = 0, e = 0;
		for (uint32_t i = 0; i < SECTOR; i++) {
			uint8_t g = o->group[i];
			if (g != 0 && to[g] == 0) {
				to[g] = ++n;
				e |= (uint8_t)((o->erases >> g & 1u) << n);
			}
			o->group[i] = to[g];
		}
		o->groups = n;
		o->erases = e;
	}
}

static void show(uint32_t how)		// what this start sees: 0 all old, 1 all new, else a mix by number
{
	mix_seed = how;
	for (unsigned u = 0; u < 2; u++) {
		for (unsigned g = 1; g <= GROUPS; g++) {
			pick[u][g] = (uint8_t)(how < 2 ? how : mix(how * 41u + u * 7u + g) % 4u);
		}
		if (nand) {
			unsigned n = w.sector[u].nand.contents;
			shown[u] = how == 0 ? 0 : how == 1 ? n - 1u : mix(how * 41u + u) % n;
#ifndef LAYER_STAYS_OPEN
			if (!plan.unsettled && n > 1) {		// from now on this, until it is written
				memmove(w.sector[u].nand.content[0], w.sector[u].nand.content[shown[u]], SECTOR);
				w.sector[u].nand.contents = 1;
				shown[u] = 0;
			}
#endif
		}
	}
}

static bool open_bytes(void)
{
	return nand ? w.sector[0].nand.contents > 1 || w.sector[1].nand.contents > 1 :
	       w.sector[0].nor.groups != 0 || w.sector[1].nor.groups != 0;
}

static void fresh(uint8_t fill)
{
	memset(&w, 0, sizeof(w));
	for (unsigned u = 0; u < 2; u++) {
		if (nand) {
			memset(w.sector[u].nand.content[0], fill, SECTOR);
			w.sector[u].nand.contents = 1;
		} else {
			memset(w.sector[u].nor.high, fill, SECTOR);
			memset(w.sector[u].nor.low, fill, SECTOR);
		}
	}
	w.c.allowed = 1u << RESULT_NONE;
}

static void newer_format(int u)			// as newer firmware would leave it
{
	uint8_t b[SECTOR];

	memset(b, 0xFF, sizeof(b));
	memset(b, 0, 32);
	memcpy(b, "CFDC\2", 5);
	b[8] = 9;
	uint32_t crc = storage_crc32(0, b, 28);
	for (unsigned i = 0; i < 4; i++) {
		b[28 + i] = (uint8_t)(crc >> (8u * i));
	}
	b[64] = 0;
	w.c.newer = (uint8_t)(u + 1);
	if (nand) {
		memcpy(w.sector[u].nand.content[0], b, SECTOR);
		w.sector[u].nand.contents = 1;
	} else {
		memset(&w.sector[u], 0, sizeof(w.sector[u]));
		memcpy(w.sector[u].nor.high, b, SECTOR);
		memcpy(w.sector[u].nor.low, b, SECTOR);
	}
}

// --- One start, and one sync after it ---

typedef enum { FAULT_FOUND = -1, NOT_DONE, SYNCED } round_t;

static uint8_t is(int u, uint32_t i)
{
	return nand ? w.sector[u].nand.content[shown[u]][i] : nor_byte(u, i);
}

// Limit 1: an entry without its seal is at the last step but one, so nothing two above it can settle it
static bool steps_used_up(void)
{
	for (uint32_t i = 0; i < 2u * SECTOR; i += SLOT) {
		int u = (int)(i / SECTOR);
		uint32_t a = i % SECTOR, seal = 0;
		for (uint32_t k = 0; k < 4; k++) {
			seal |= is(u, a + AT_SEAL + k);
		}
		if (seal != 0 && is(u, a + AT_STEP + STEPS - 2u) == 0 && is(u, a + AT_STEP + STEPS - 1u) != 0) {
			return true;
		}
	}
	return false;
}

// Limit 2: NOR, no free place in either list
static bool lists_full(void)
{
	bool full = !nand;
	for (int u = 0; u < 2; u++) {
		uint8_t all = 0xFF;
		for (uint32_t i = SECTOR - SLOT; i < SECTOR; i++) {
			all &= is(u, i);
		}
		full = full && all != 0xFF;
	}
	return full;
}

static round_t one_round(bool with_sync)
{
	decision_t d;
	const uint8_t id[DECISION_ID_LEN] = { 3 };

	off = hit = saw_newer = false;
	reads = changes = erases = wrote = 0;
	if (setjmp(stop) != 0) {
		return FAULT_FOUND;
	}
	starting = true;
	decision_start(&d, 0);
	starting = false;
	unsigned r = d.state == DECISION_NONE ? RESULT_NONE : d.state == DECISION_MADE ? d.answer :
		     d.state == DECISION_NEWER ? RESULT_NEWER : RESULT_UNKNOWN;
	bool error = hit || plan.sector >= 0;
	NOTE(" =%u%s\n", r, off ? " off" : "");
	if (nand && plan.unsettled) {
		if (r != RESULT_UNKNOWN || decision_prepare(&d) || decision_write(&d, 1, id)) {
			fail("goes on over flash that may still change");
		}
		return NOT_DONE;
	}
	if (off) {
		return NOT_DONE;
	}
	bool at_limit = r == RESULT_UNKNOWN && steps_used_up();
	if (at_limit) {
		limit_1++;
		w.c.allowed |= 1u << RESULT_UNKNOWN;
	}
	if (saw_newer != (r == RESULT_NEWER)) {
		fail(saw_newer ? "a newer format that was read is not reported" : "a newer format from nowhere");
	}
	if (r == RESULT_NEWER) {
		if (decision_prepare(&d)) {
			fail("goes on over a newer format");
		}
		return NOT_DONE;
	}
	if (w.c.newer == 0) {
		bool tells = r != RESULT_UNKNOWN || (!error && !at_limit);
		if (!(w.c.allowed >> r & 1u) && !(r == RESULT_UNKNOWN && error)) {
			NOTE(" result %u, allowed %x\n", r, w.c.allowed);
			fail("a result that is not allowed");
		}
		if (tells) {
			w.c.allowed = (uint16_t)(1u << r);
		}
	}
	if (!with_sync) {
		return NOT_DONE;
	}
	long before = wrote;
	bool ready = decision_prepare(&d);
	error = error || hit || plan.sector >= 0;
	if (ready != d.ready) {
		fail("ready is not what prepare returned");
	}
	if (!ready) {
		if (plan.unsettled && d.state != DECISION_UNKNOWN) {
			fail("an answer on flash that may still change");
		}
		if (!off && !error && d.state != DECISION_NEWER) {
			if (!lists_full()) {
				fail("a sync is refused without an error");
			}
			limit_2++;
		}
		if (wrote != before && r == RESULT_UNKNOWN) {
			w.c.allowed |= 1u << RESULT_UNKNOWN;
		}
		before = wrote;
		if (!off && (decision_prepare(&d) || decision_write(&d, 1, id) || wrote != before)) {
			fail("goes on after an error");
		}
		return NOT_DONE;
	}
	if (plan.unsettled) {
		fail("goes on over flash that may still change");
	}
	if (saw_newer) {
		fail("goes on over a newer format");
	}
	w.c.newer = 0;				// it could not be read, and it is gone
	if (r == RESULT_UNKNOWN) {
		w.c.allowed = 1u << RESULT_UNKNOWN;
	}
	do {
		w.c.last = (uint8_t)(w.c.last % TOP_ANSWER + 1u);
	} while (w.c.allowed >> w.c.last & 1u);
	bool written = decision_write(&d, w.c.last, id);
	if (plan.unsettled && (written || d.state != DECISION_UNKNOWN)) {
		fail("an answer on flash that may still change");
	}
	if (written == d.ready) {
		fail("does not say whether the answer may have landed");
	}
	if (written) {
		w.c.allowed = (uint16_t)(1u << w.c.last);
		return SYNCED;
	}
	if (!hit && plan.sector < 0) {
		fail("a write is refused without an error");
	}
	w.c.allowed |= (uint16_t)(1u << w.c.last);
	before = wrote;
	if (!off && (decision_prepare(&d) || !d.ready || wrote != before)) {
		fail("goes on after an error");
	}
	return NOT_DONE;
}

static void no_fault(void)
{
	memset(&plan, 0, sizeof(plan));
	plan.sector = -1;
	plan.erase_cut = -1;
}

// --- Random lives ---

static uint32_t rng;
static unsigned long rounds, faults;

static uint32_t rnd(uint32_t n)
{
	rng ^= rng << 13;
	rng ^= rng >> 17;
	rng ^= rng << 5;
	return rng % n;
}

static void random_plan(bool prone, bool *with_sync)
{
	unsigned k = rnd(5);

	no_fault();
	*with_sync = rnd(8) != 0;
	if (rnd(3) == 0) {
		plan.sector = (int)rnd(2);
		plan.bad = (bad_t)rnd(4);
	}
	if (rnd(12) != 0) {
		plan.fault = k == 0 ? READ_ERROR : k == 1 ? CHANGE_ERROR : k == 4 ? LIE : k == 2 || prone ? CUT : NO_FAULT;
	}
	plan.at = (long)(plan.fault == READ_ERROR ? rnd(rnd(2) ? 40 : 250) : rnd(rnd(2) ? 9 : 60));
	plan.land = (int)rnd(3);
	if (plan.fault != READ_ERROR && rnd(3) == 0) {
		plan.at = -1 - (long)rnd(rnd(2) ? 1 : 4);
	}
	if (rnd(10) == 0) {
		plan.sector = 2;
		plan.bad = rnd(4) ? BAD_START : BAD_READ;
	}
	plan.erase_cut = rnd(3) ? -1 : (long)rnd(3);
	plan.unsettled = nand && rnd(12) == 0;
	if (nand && !plan.unsettled && rnd(8) == 0) {
		plan.fault = UNSETTLES;
	}
	if (rnd(12) == 0) {			// a sector that refuses its zeros, then an erase that is cut
		no_fault();
		plan.sector = (int)rnd(2);
		plan.bad = BAD_WRITE;
		plan.erase_cut = 0;
		*with_sync = true;
	}
}

static bool one_life(void)
{
	static const uint8_t fill[] = { 0x42, 0 };
	trace_len = 0;
	fresh(rnd(5) == 0 ? fill[rnd(2)] : 0xFF);
	bool prone = rnd(3) != 0;
	for (unsigned stages = 2u + rnd(8); stages > 0; stages--) {
		bool with_sync;
		random_plan(prone, &with_sync);
		__typeof__(plan) p = plan;
		uint32_t how = rnd(3) ? rnd(2) : 2u + rnd(1000);
		if (w.c.newer == 0 && rnd(60) == 0) {
			newer_format((int)rnd(2));
			NOTE("newer format in %d\n", w.c.newer - 1);
		}
		for (unsigned n = rnd(4) ? 1u : rnd(2) ? 1u + rnd(6) : 24u + rnd(12); n > 0; n--) {
			plan = p;
			show(how);
			NOTE("sync %d, sector %d bad %d, fault %d at %ld, show %u:", with_sync, p.sector, p.bad, p.fault, p.at,
			     (unsigned)how);
			rounds++;
			if (one_round(with_sync) == FAULT_FOUND) {
				return false;
			}
			faults += hit;
			tidy();
		}
		for (unsigned n = rnd(4) ? 0 : 3; n > 0; n--) {		// starts alone: always the same result
			no_fault();
			show(n > 1 ? n - 2u : 2u + rnd(1000));
			NOTE("start:");
			rounds++;
			if (one_round(false) == FAULT_FOUND) {
				return false;
			}
			tidy();
		}
	}
	unsigned bad = rnd(3);
	for (unsigned i = 0; i < 5; i++) {	// syncs that must work. On NAND one with a sector that must be erased first
		no_fault();
		if (i == 1 && bad != 0 && nand) {
			plan.sector = (int)bad - 1;
			plan.bad = BAD_READ;
		}
		show(i & 1u ? 0 : 1u + rnd(9));
		NOTE("last %u, sector %d:", i, plan.sector);
		rounds++;
		round_t r = one_round(i < 4);
		if (r == FAULT_FOUND) {
			return false;
		}
		if (i < 4 && r != SYNCED && w.c.newer == 0 && !lists_full()) {
			reason = "no way to recover";
			return false;
		}
		tidy();
	}
	return true;
}

// --- Every place ---

#define ROOM		((size_t)1500u << 20)
#define MAX_STATES	6000000
#define TABLE		16000057	// prime, more than twice as many
static uint8_t *room;
static size_t room_used, *state_at;
static long states;
static uint64_t *table;
static bool room_full;
static uint8_t packed[2u * (CONTENTS * SECTOR * 4u + 64u)];

static uint8_t *pack_bytes(uint8_t *p, const uint8_t *b, uint8_t usual)	// runs of bytes that are not the usual one
{
	for (uint32_t i = 0; i < SECTOR; ) {
		uint32_t e = i;
		if (b[i] == usual) {
			i++;
			continue;
		}
		while (e < SECTOR && b[e] != usual && e - i < 250u) {
			e++;
		}
		*p++ = (uint8_t)(e - i);
		*p++ = (uint8_t)i;
		*p++ = (uint8_t)(i >> 8);
		memcpy(p, b + i, e - i);
		p += e - i;
		i = e;
	}
	*p++ = 0;
	return p;
}

static const uint8_t *unpack_bytes(const uint8_t *p, uint8_t *b, uint8_t usual)
{
	memset(b, usual, SECTOR);
	while (*p != 0) {
		memcpy(b + (p[1] | (uint32_t)p[2] << 8), p + 3, *p);
		p += 3u + *p;
	}
	return p + 1;
}

static void remember(void)			// a state that is new
{
	uint8_t *p = packed;
	uint64_t h = 1469598103934665603ull;

	tidy();
	memcpy(p, &w.c, sizeof(w.c));
	p += sizeof(w.c);
	for (unsigned u = 0; u < 2; u++) {
		const nor_t *o = &w.sector[u].nor;
		const nand_t *s = &w.sector[u].nand;
		*p++ = nand ? s->contents : o->groups;
		*p++ = nand ? 0 : o->erases;
		for (unsigned i = 0; nand && i < s->contents; i++) {
			p = pack_bytes(p, s->content[i], 0xFF);
		}
		if (!nand) {
			p = pack_bytes(p, o->high, 0xFF);
			p = pack_bytes(p, o->low, 0xFF);
			p = pack_bytes(p, o->group, 0);
		}
	}
	size_t n = (size_t)(p - packed);
	for (size_t i = 0; i < n; i++) {
		h = (h ^ packed[i]) * 1099511628211ull;
	}
	h |= h == 0;
	size_t t = (size_t)(h % TABLE);
	while (table[t] != 0) {
		if (table[t] == h) {
			return;
		}
		t = (t + 1u) % TABLE;
	}
	if (states == MAX_STATES || room_used + n > ROOM) {
		room_full = true;
		return;
	}
	table[t] = h;
	state_at[states++] = room_used;
	memcpy(room + room_used, packed, n);
	room_used += n;
}

static void recall(long q)
{
	const uint8_t *p = room + state_at[q];

	memset(&w, 0, sizeof(w));
	memcpy(&w.c, p, sizeof(w.c));
	p += sizeof(w.c);
	for (unsigned u = 0; u < 2; u++) {
		nor_t *o = &w.sector[u].nor;
		nand_t *s = &w.sector[u].nand;
		uint8_t a = *p++, b = *p++;
		if (nand) {
			s->contents = a;
			for (unsigned i = 0; i < a; i++) {
				p = unpack_bytes(p, s->content[i], 0xFF);
			}
		} else {
			o->groups = a;
			o->erases = b;
			p = unpack_bytes(p, o->high, 0xFF);
			p = unpack_bytes(p, o->low, 0xFF);
			p = unpack_bytes(p, o->group, 0);
		}
	}
}

static world_t from;
#define UNSETTLED	6			// after the ways to be bad, two sectors each

static round_t again(uint32_t how, int bad, bool with_sync)	// from the state in hand. bad -1: every sector is good
{
	w = from;
	no_fault();
	if (bad == UNSETTLED) {
		plan.unsettled = true;
	} else if (bad >= 0) {
		plan.sector = bad % 2;
		plan.bad = (bad_t)(bad / 2);
	}
	show(how);
	trace_len = 0;
	NOTE("show %u, bad %d, sync %d:", (unsigned)how, bad, with_sync);
	rounds++;
	return one_round(with_sync);
}

// The state in hand with every fault at every place of the next start and sync
static bool every_place(unsigned max_faults, unsigned max_clean, uint32_t how, int bad)
{
	bool more = from.c.faults < max_faults;

	if (bad < 0 && open_bytes()) {
		if (again(how, bad, false) == FAULT_FOUND) {
			return false;
		}
		remember();
	}
	round_t r = again(how, bad, true);
	if (r == FAULT_FOUND) {
		return false;
	}
	if (bad < 0 && r != SYNCED && w.c.newer == 0 && from.c.newer == 0) {
		reason = "no way to recover";
		return false;
	}
	const long places[] = { [CUT] = changes, [CHANGE_ERROR] = changes, [READ_ERROR] = reads,
				[UNSETTLES] = changes };
	w.c.faults = (uint8_t)(from.c.faults + (bad >= 0));
	w.c.clean = bad < 0 ? (uint8_t)(from.c.clean + 1u) : 0;
	if (w.c.clean <= max_clean) {
		remember();
	}
	for (fault_t f = CUT; more && bad != UNSETTLED && f <= (nand ? UNSETTLES : READ_ERROR); f++) {
		for (long at = 0; at < places[f]; at++) {
			// A cut twice, an error both ways, and one that unsettles also with the change done
			for (int n = 0; n < (f == READ_ERROR ? 1 : f == UNSETTLES ? 3 : 2); n++) {
				world_t first = w;
				w = from;
				if (f == CUT && n == 1) {
					w = first;		// what the first one left
				}
				no_fault();
				plan.sector = bad < 0 ? -1 : bad % 2;
				plan.bad = bad < 0 ? BAD_START : (bad_t)(bad / 2);
				plan.fault = f;
				plan.at = at;
				plan.land = n;
				show(how);
				trace_len = f == CUT && n == 1 ? trace_len : 0;
				NOTE("show %u, bad %d, fault %d at %ld:", (unsigned)how, bad, f, at);
				rounds++;
				if (one_round(true) == FAULT_FOUND) {
					return false;
				}
				if (!hit) {
					break;
				}
				faults++;
				w.c.faults = (uint8_t)(from.c.faults + 1u);
				w.c.clean = 0;
				remember();
			}
		}
	}
	return true;
}

static void put_entry(uint32_t slot, uint8_t kind, uint8_t second_step)	// in sector 1, settled
{
	uint8_t b[SLOT];

	memset(b, 0xFF, sizeof(b));
	memset(b, 0, AT_SEAL + 4u);
	memcpy(b, "CFDC\1", 5);
	b[5] = b[8] = kind == 0;			// answer 1, number 1
	b[6] = kind;
	uint32_t crc = storage_crc32(0, b, 28);
	for (unsigned i = 0; i < 4; i++) {
		b[28 + i] = (uint8_t)(crc >> (8u * i));
	}
	b[AT_STEP] = 0;
	b[AT_STEP + 1u] = second_step;
	if (nand) {
		memcpy(w.sector[1].nand.content[0] + slot * SLOT, b, SLOT);
	} else {
		memcpy(w.sector[1].nor.high + slot * SLOT, b, SLOT);
		memcpy(w.sector[1].nor.low + slot * SLOT, b, SLOT);
	}
}

// An answer, then "cannot tell" in every other place: each one counts, or was cut and settled as not counting
static void full_list(bool unknown)
{
	fresh(0xFF);
	put_entry(0, 0, 0xFF);
	for (uint32_t i = 1; i < SECTOR / SLOT; i++) {
		put_entry(i, 1, unknown ? 0xFF : 0);
	}
	w.c.last = 1;
	w.c.allowed = 1u << (unknown ? (unsigned)RESULT_UNKNOWN : 1u);
}

static bool every_state(unsigned max_faults, unsigned max_clean, char fill, uint32_t part, uint32_t parts)
{
	room = malloc(ROOM);
	state_at = malloc(MAX_STATES * sizeof(*state_at));
	table = calloc(TABLE, sizeof(*table));
	if (room == NULL || state_at == NULL || table == NULL) {
		reason = "no memory";
		return false;
	}
	if (fill == 'a' || fill == 'u') {
		full_list(fill == 'u');
	} else {
		fresh(fill == 'b' ? 0xFF : fill == 'f' ? 0x42 : 0);
	}
	remember();
	for (long q = 0; q < states; q++) {
		recall(q);
		from = w;
		if (from.c.faults == 1 && mix((uint32_t)q) % parts != part) {
			continue;
		}
		uint32_t shows = open_bytes() ? 5 : 1;
		for (uint32_t how = 0; how < shows; how++) {
			for (int bad = -1; bad < (from.c.faults >= max_faults ? 0 : nand ? UNSETTLED + 1 : UNSETTLED); bad++) {
				w = from;
				if (!every_place(max_faults, max_clean, how, bad)) {
					return false;
				}
			}
		}
		for (int u = 0; from.c.faults <= 1 && max_faults > 1 && from.c.newer == 0 && u < 2; u++) {
			w = from;			// newer firmware was here in between
			newer_format(u);
			w.c.faults = (uint8_t)(max_faults - 1u);
			remember();
		}
	}
	return true;
}

int main(int argc, char **argv)
{
	bool lives = argc == 5 && strcmp(argv[1], "lives") == 0, ok = true;

	if (!lives && !(argc == 8 && strcmp(argv[1], "faults") == 0)) {
		fprintf(stderr, "decisionModelTest: see the top of decisionModelTest.c\n");
		return 2;
	}
	nand = strcmp(argv[2], "nand") == 0;
	flash.replace = nand ? flash_replace : NULL;
	flash.settled = nand ? flash_settled : NULL;
	if (lives) {
		rng = 1u + (uint32_t)strtoul(argv[4], NULL, 0) * 7919u;
		for (unsigned long n = strtoul(argv[3], NULL, 0); ok && n > 0; n--) {
			ok = one_life();
		}
	} else {
		ok = every_state((unsigned)atoi(argv[3]), (unsigned)atoi(argv[4]),
				 argv[5][0], (uint32_t)atoi(argv[6]), (uint32_t)atoi(argv[7]));
		if (ok && room_full) {
			ok = false;
			reason = "no room for every state";
		}
	}
	if (!ok) {
		printf("%s\nFAULT %s\n", trace_len > 2600 ? trace + trace_len - 2600 : trace, reason);
	}
	printf("decisionModelTest: %s %s: %lu rounds, %lu faults, %ld states, limits %lu and %lu, %s\n", argv[1], argv[2],
	       rounds, faults, states, limit_1, limit_2, ok ? "ok" : "failed");
	return ok ? 0 : 1;
}
