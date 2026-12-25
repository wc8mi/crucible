// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Every order of power cuts, read errors and repeated syncs over core/storage/decision_record.c, with the program that is
// to use it (docs/spec/decision-record.md 6): two private banks, the caller ID list with a record of its own, the
// journal of an edit on the radio, and unfinished work of older firmware. decisionRecordRuns.py runs it.
//
//   decisionModelTest <plan> <program rule broken or 0> <cut limit, 0 none, -1 the plan's> <1: keep every content apart>
//
// The record's code is the firmware's. Only the flash below it and the program above it are a model. A sector is the
// SET of contents it may show, and each start picks one:
//   NOR   a cut write leaves the bytes of that write old, new or junk; nothing else changes. A finished write acts on
//         every content of the set. A cut erase leaves each field on its own old, junk or blank.
//   NAND  every write is a new copy of the whole sector, and a cut one leaves the old or the new content. Writing what
//         is already there writes nothing, so it finishes nothing. A start that passes over a newer copy writes the
//         older content again. At most four cut writes of one sector without a start in between.
// A checksummed body never becomes valid by chance.
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "board.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

typedef uint8_t u8;

// --- What the firmware's code needs around it ---

static bool flash_read(uint32_t a, void *buf, uint32_t n);
static bool flash_write(uint32_t a, const void *buf, uint32_t n);
static bool flash_erase(uint32_t a);
static hal_flash_t flash = { .erase_size = STORAGE_SECTOR, .size = 0x10000u, .read = flash_read, .write = flash_write,
			     .erase = flash_erase };
const board_t board = { .flash = &flash };
void storage_lock(void) {}
void storage_unlock(void) {}

uint32_t storage_crc32(uint32_t crc, const void *buf, uint32_t len)
{
	static uint32_t table[256];
	const u8 *p = buf;
	if (table[1] == 0) {
		for (uint32_t i = 0; i < 256; i++) {
			uint32_t c = i;
			for (int k = 0; k < 8; k++) {
				c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
			}
			table[i] = c;
		}
	}
	crc = ~crc;
	while (len--) {
		crc = table[(crc ^ *p++) & 0xFFu] ^ (crc >> 8);
	}
	return ~crc;
}

// --- The state ---

enum { BLANK, ENTRY, PART, JUNK, ZEROS, NEWER };	// PART: a cut write of this very entry. NEWER: a later format
enum { ANS_P = 1, ANS_Q, NOTVALID, VALID };
#define MAXC	1600
typedef struct { uint16_t steps, nsteps; u8 body, num, ans, id, seal, note; } content_t;	// steps: a bit per step
typedef struct { int n; content_t v[MAXC]; } sector_t;

typedef struct {
	sector_t rec[2][2];		// [codeplug, caller ID list][sector]
	struct {
		u8 bank[3];		// the identity in A (always 1), P and Q; 0: mixed or empty
		u8 list;		// the identity of the caller ID list, 1: the list from before, 0: mixed
		u8 oldwork;		// traces of old unfinished work: the list may be mixed
		u8 jbank, jid;		// the journal: a finished edit for this bank, made on this codeplug
		u8 cur, maybe;		// what the radio used last; the sync whose decision has begun
		u8 lcur, lmaybe, lnone;	// the same for the list, 0: no names; lnone: "not valid" may have begun
		u8 doubt;		// a read error has happened: "cannot tell" is allowed
		u8 told, ltold;		// the identity the program was told is done
	} w;
	u8 cuts;			// since a sync last finished; with read errors: in all
} state_t;

static const struct plan { const char *name; int nand, errors, foreign, list, oldwork, newer, cuts; } plans[] = {
	{ "NOR", 0, 0, 0, 0, 0, 0, 0 },
	{ "NOR, foreign bytes", 0, 0, 1, 0, 0, 0, 0 },
	{ "NOR, unreadable", 0, 1, 0, 0, 0, 0, 5 },
	{ "NOR, foreign, unreadable", 0, 1, 1, 0, 0, 0, 5 },
	{ "NOR, list", 0, 0, 0, 1, 0, 0, 3 },
	{ "NOR, list, old work", 0, 0, 1, 1, 1, 0, 3 },
	{ "NOR, list, unreadable", 0, 1, 0, 1, 0, 0, 4 },
	{ "NOR, newer format", 0, 0, 0, 0, 0, 1, 0 },
	{ "NAND", 1, 0, 0, 0, 0, 0, 0 },
	{ "NAND, foreign bytes", 1, 0, 1, 0, 0, 0, 0 },
	{ "NAND, unreadable", 1, 1, 0, 0, 0, 0, 5 },
	{ "NAND, foreign, unreadable", 1, 1, 1, 0, 0, 0, 5 },
	{ "NAND, list", 1, 0, 0, 1, 0, 0, 4 },
	{ "NAND, list, old work", 1, 0, 1, 1, 1, 0, 4 },
	{ "NAND, list, unreadable", 1, 1, 0, 1, 0, 0, 4 },
	{ "NAND, newer format", 1, 0, 0, 0, 0, 1, 0 },
};
// Rules of the program, not of the record: decisionRecordRuns.py breaks those in a copy of the source
enum { KEPT, FILL_FIRST, SAME_BANK, JOURNAL_KEPT, LIST_LATE, LIST_EARLY, LIST_NO_MARK, OLDWORK_KEPT, OLDWORK_LATE, TOLD_EARLY,
       NO_SKIP };

static struct plan P;
static int bad;
static bool apart;
static state_t s;

// One start is one list of choices; the search counts them up like a number
#define MAXPICK	400
static int pick[MAXPICK], lim[MAXPICK], npick, at;

static int choose(int n)
{
	if (n <= 1) {
		return 0;
	}
	if (at == npick) {
		if (npick == MAXPICK) {
			abort();
		}
		pick[npick++] = 0;
	}
	lim[at] = n;
	return pick[at++];
}

enum { CUT = 1, PRUNE, FAULT };		// how a start ends before its time
static jmp_buf out;
static const char *fault;
static void leave(int how) { longjmp(out, how); }
static void wrong(const char *why) { fault = why; leave(FAULT); }

// --- Sets of contents ---

static const content_t blank;
static const content_t foreign = { 2, 2, JUNK, 0, 0, 0, 1, JUNK };

static bool same(const content_t *a, const content_t *b) { return memcmp(a, b, sizeof(*a)) == 0; }
static void only(sector_t *q, content_t c) { q->n = 1; q->v[0] = c; }

static void push(sector_t *q, content_t c)
{
	if (q->n == MAXC) {
		abort();
	}
	q->v[q->n++] = c;
}

static void insert(sector_t *q, content_t c)		// sorted, each once
{
	int lo = 0, hi = q->n;
	while (lo < hi) {
		int m = (lo + hi) / 2, d = memcmp(&q->v[m], &c, sizeof(c));
		if (d == 0) {
			return;
		}
		if (d < 0) {
			lo = m + 1;
		} else {
			hi = m;
		}
	}
	if (q->n == MAXC) {
		abort();
	}
	memmove(&q->v[lo + 1], &q->v[lo], (size_t)(q->n - lo) * sizeof(c));
	q->v[lo] = c;
	q->n++;
}

static void copy(sector_t *to, const sector_t *from)
{
	to->n = from->n;
	memcpy(to->v, from->v, (size_t)from->n * sizeof(content_t));
}

static void copy_state(state_t *to, const state_t *from)
{
	for (int i = 0; i < 4; i++) {
		copy(&to->rec[i / 2][i % 2], &from->rec[i / 2][i % 2]);
	}
	to->w = from->w;
	to->cuts = from->cuts;
}

static int high(int w)
{
	int h = 0;
	for (int i = 1; i < 16; i++) {
		h = (w >> i & 1) ? i : h;
	}
	return h;
}

// --- The flash ---

#define USED	384u			// the bytes of a unit the record may touch
static content_t now[2][2];		// what each sector shows at this start
static bool err[2][2];			// or that it can't be read
static u8 img[2][2][USED];		// now, as bytes
static bool off;			// the power is off

static void put32(u8 *p, uint32_t v)
{
	for (int i = 0; i < 4; i++) {
		p[i] = (u8)(v >> (8 * i));
	}
}

static void entry_bytes(u8 b[32], const content_t *c)
{
	memset(b, 0, 32);
	memcpy(b, "CFDC", 4);
	b[4] = c->body == NEWER ? 2 : 1;
	b[5] = c->ans;
	put32(&b[8], c->num);
	b[12] = c->id;
	put32(&b[28], storage_crc32(0, b, 28));
}

static void render(int r, int x)
{
	const content_t *c = &now[r][x];
	u8 *b = img[r][x];

	memset(b, 0xFF, USED);
	if (c->body == ENTRY || c->body == NEWER || c->body == PART) {
		entry_bytes(b, c);
		if (c->body == PART) {
			memset(b + 24, 0xFF, 8);
		}
	} else if (c->body != BLANK) {
		memset(b, c->body == ZEROS ? 0 : 0x42, 32);
	}
	for (int h = 1; h < 16; h++) {
		if (c->steps >> h & 1) {
			b[64 + h - 1] = 0;
		}
		if (c->nsteps >> h & 1) {
			b[320 + h - 1] = 0;
		}
	}
	if (c->seal) {
		memset(b + 128, 0, 4);
	}
	if (c->note != BLANK) {
		memcpy(b + 256, "CFDN", 4);
		put32(b + 260, storage_crc32(0, b + 256, 4));
		if (c->note == PART) {
			memset(b + 262, 0xFF, 2);
		} else if (c->note != ENTRY) {
			memset(b + 256, c->note == ZEROS ? 0 : 0x42, 8);
		}
	}
}

typedef enum { BODY, STEP, SEAL, NOTE, NSTEP, ZERO, ZERON } field_t;

static content_t put(content_t c, field_t f, const content_t *e, bool part)
{
	bool mine;
	switch (f) {
	case STEP: c.steps |= e->steps; break;
	case SEAL: c.seal = 1; break;
	case NSTEP: c.nsteps |= e->nsteps; break;
	case ZERON: c.note = part ? JUNK : ZEROS; break;
	case ZERO: c.body = part ? JUNK : ZEROS; c.num = c.ans = c.id = 0; break;
	case NOTE:
		if (c.note == BLANK || c.note == PART) {
			c.note = part ? PART : ENTRY;
		}
		break;
	case BODY:
		mine = c.num == e->num && c.ans == e->ans && c.id == e->id;
		if (c.body == BLANK || (c.body == PART && mine)) {
			c.body = part ? PART : ENTRY;
			c.num = e->num;
			c.ans = e->ans;
			c.id = e->id;
		} else if (!(c.body == ENTRY && mine)) {
			c.body = JUNK;
			c.num = c.ans = c.id = 0;
		}
		break;
	}
	return c;
}

// 0 finished, 1 cut in it, 2 cut before it. With the list, a write of the codeplug's record is never cut inside: the
// plans without the list do that
static int fate(int r)
{
	int k = choose(P.list && r == 0 ? 2 : 3);
	return P.list && r == 0 && k ? 2 : k;
}

static void newest(sector_t *q, content_t c)		// NAND: the oldest first
{
	if (q->n >= 5) {
		leave(PRUNE);
	}
	if (!same(&q->v[q->n - 1], &c)) {
		push(q, c);
	}
}

static bool program(int r, int x, field_t f, const content_t *e)
{
	static sector_t o;
	sector_t *q = &s.rec[r][x];
	content_t w = put(now[r][x], f, e, false);

	if (P.nand && same(&w, &now[r][x])) {
		return true;
	}
	int k = fate(r);
	if (k == 0) {
		if (P.nand) {
			only(q, w);
		} else {
			o.n = 0;
			for (int i = 0; i < q->n; i++) {
				insert(&o, put(q->v[i], f, e, false));
			}
			copy(q, &o);
		}
		now[r][x] = w;
		render(r, x);
		return true;
	}
	if (k == 1 && P.nand) {
		newest(q, w);
	} else if (k == 1) {
		copy(&o, q);
		for (int i = 0; i < o.n; i++) {
			insert(q, put(o.v[i], f, e, true));
			insert(q, put(o.v[i], f, e, false));
		}
	}
	off = true;
	return false;
}

static bool flash_erase(uint32_t a)
{
	static sector_t o;
	int r = (int)(a >> 15), x = (int)(a >> 12 & 7u);
	if (a % STORAGE_SECTOR || r > 1 || x > 1) {
		wrong("an erase outside the record");
	}
	if (off) {
		return false;
	}
	sector_t *q = &s.rec[r][x];
	int k = fate(r);
	if (k == 0) {
		only(q, blank);
		now[r][x] = blank;
		err[r][x] = false;
		render(r, x);
		return true;
	}
	if (k == 1 && P.nand) {
		newest(q, blank);
	} else if (k == 1) {
		copy(&o, q);
		for (int i = 0; i < o.n; i++) {
			const content_t *c = &o.v[i];
			for (int v = 0; v < 60; v++) {
				int b = v / 20, l = v / 5 % 4, n = v % 5;
				content_t d = blank;
				d.seal = l & 1;
				d.steps = l & 2 ? 6 : 2;	// a step word may say anything
				if (b == 1 && (c->body == ENTRY || c->body == NEWER)) {
					d.body = c->body;
					d.num = c->num;
					d.ans = c->ans;
					d.id = c->id;
				} else {
					d.body = b ? JUNK : BLANK;
				}
				d.note = n == 0 ? BLANK : n < 3 ? JUNK : c->note == PART || c->note == ZEROS ? JUNK : c->note;
				d.nsteps = n & 1 ? 2 : 6;
				insert(q, d);
			}
		}
	}
	off = true;
	return false;
}

static bool flash_read(uint32_t a, void *buf, uint32_t n)
{
	int r = (int)(a >> 15), x = (int)(a >> 12 & 7u);
	uint32_t at_unit = a % STORAGE_SECTOR;
	if (r > 1 || x > 1 || at_unit + n > USED) {
		wrong("a read outside the record");
	}
	if (off || err[r][x]) {
		return false;
	}
	memcpy(buf, &img[r][x][at_unit], n);
	return true;
}

static bool all_zero(const u8 *p, uint32_t n)
{
	while (n > 0 && p[n - 1] == 0) {
		n--;
	}
	return n == 0;
}

static bool flash_write(uint32_t a, const void *buf, uint32_t n)
{
	int r = (int)(a >> 15), x = (int)(a >> 12 & 7u);
	uint32_t f = a % STORAGE_SECTOR;
	const u8 *b = buf;
	content_t e = blank;
	bool z = all_zero(b, n);

	if (r > 1 || x > 1) {
		wrong("a write outside the record");
	}
	if (off) {
		return false;
	}
	if (P.nand && err[r][x]) {
		return false;		// the layer reads the sector first
	}
	if (now[r][x].body == NEWER) {
		wrong("a newer format is changed");
	}
	if (n == 1 && z && ((f >= 64 && f < 128) || (f >= 320 && f < 384))) {
		uint32_t h = f % 64u + 1u;
		if (h > 14) {
			leave(PRUNE);	// the full word is decisionRecordTest's
		}
		e.steps = e.nsteps = (uint16_t)(1u << h);
		return program(r, x, f < 128 ? STEP : NSTEP, &e);
	}
	if (f == 0 && n == 32 && z) {
		return program(r, x, ZERO, &e);
	}
	if (f == 256 && n == 8 && z) {
		return program(r, x, ZERON, &e);
	}
	if (f == 128 && n == 4 && z) {
		return program(r, x, SEAL, &e);
	}
	if (f == 256 && n == 8) {
		return program(r, x, NOTE, &e);
	}
	if (f == 0 && n == 32) {
		u8 want[32];
		e.body = ENTRY;
		e.ans = b[5];
		e.num = b[8];
		e.id = b[12];
		entry_bytes(want, &e);
		if (memcmp(b, want, 32) != 0) {
			wrong("an entry that isn't one");
		}
		return program(r, x, BODY, &e);
	}
	wrong("a write the record doesn't have");
	return false;
}

// --- The radio and the program ---

enum { NEVER = 100, UNKNOWN, NEWERFMT };
static decision_t rec[2];

static int answer(int r)
{
	switch (rec[r].state) {
	case DECISION_NONE: return NEVER;
	case DECISION_MADE: return rec[r].answer;
	case DECISION_NEWER: return NEWERFMT;
	default: return UNKNOWN;
	}
}

static void cut_here(void)
{
	if (choose(2)) {
		leave(CUT);
	}
}

static bool prepare(int r)
{
	bool ok = decision_prepare(&rec[r]);
	if (off) {
		if (ok) {
			wrong("a cut in decision_prepare is told as done");
		}
		leave(CUT);
	}
	return ok;
}

static void decide(int r, int ans, int id)
{
	u8 b[DECISION_ID_LEN] = { (u8)id };
	bool ok = decision_write(&rec[r], (uint8_t)ans, b);
	if (off) {
		if (ok) {
			wrong("a cut in decision_write is told as done");
		}
		leave(CUT);
	}
	if (!ok) {
		wrong("the entry does not read back");
	}
}

static void set_list(int ans, int id)
{
	if (!prepare(1)) {
		leave(CUT);
	}
	decide(1, ans, id);
}

static void look(void)			// the radio starts to use what the records say
{
	int a = answer(0), l = answer(1);

	if (a == UNKNOWN) {
		if (!s.w.doubt) {
			wrong("cannot tell after nothing but power cuts");
		}
	} else if (a != NEWERFMT) {
		int b = a == NEVER ? 0 : a, id = b <= ANS_Q ? s.w.bank[b] : 0;
		if (!id) {
			wrong("a half-written codeplug is used");
		}
		if (a != NEVER && rec[0].id[0] != id) {
			wrong("the bank does not hold what the record says");
		}
		if (id != s.w.cur && id != s.w.maybe) {
			wrong("the answer went back or changed");
		}
		if (s.w.told && id != s.w.told) {
			wrong("the program was told done, the radio uses another codeplug");
		}
		if (s.w.jbank && s.w.jbank == b && s.w.jid != id) {
			wrong("an old edit goes into the new codeplug");
		}
		s.w.cur = (u8)id;
		s.w.maybe = 0;
	} else if (!P.newer) {
		wrong("newer format from nowhere");
	}
	if (P.newer && a != NEWERFMT) {
		wrong("a newer format is not seen");
	}
	if (l == UNKNOWN && !s.w.doubt) {
		wrong("list: cannot tell after nothing but power cuts");
	}
	int names = l == NEVER || l == VALID ? s.w.list : 0;
	if (l == NEVER && (a == ANS_P || a == ANS_Q) && s.w.oldwork) {
		wrong("names from a list that old work may have mixed");
	}
	if ((l == VALID || l == NEVER) && !s.w.list) {
		wrong("names from a half-written list");
	}
	if (l == VALID && rec[1].id[0] != s.w.list) {
		wrong("list: not what the record says");
	}
	if (l != UNKNOWN) {
		if (names != s.w.lcur && !(names && names == s.w.lmaybe) && !(!names && s.w.lnone)) {
			wrong("list: the answer went back or changed");
		}
		if (s.w.ltold && names != s.w.ltold) {
			wrong("list: told done, but not used");
		}
		s.w.lcur = (u8)names;
		s.w.lmaybe = s.w.lnone = 0;
	}
}

static void old_list_not_valid(void)
{
	s.w.lnone = 1;
	set_list(NOTVALID, 0);
	s.w.lcur = s.w.lnone = 0;
}

static void sync_list(int id)
{
	if (answer(1) == VALID && rec[1].id[0] == id) {
		s.w.ltold = (u8)id;
		return;
	}
	if (bad == LIST_LATE) {
		s.w.list = 0;
		cut_here();
	}
	s.w.lnone = 1;
	if (bad != LIST_NO_MARK) {
		if (!prepare(1)) {
			return;
		}
		decide(1, NOTVALID, 0);
		s.w.lcur = s.w.lmaybe = s.w.lnone = 0;
	}
	if (bad == LIST_EARLY) {
		s.w.lmaybe = (u8)id;
		set_list(VALID, id);
	}
	s.w.list = 0;
	cut_here();
	s.w.list = (u8)id;
	cut_here();
	s.w.lmaybe = (u8)id;
	if (bad != LIST_EARLY) {
		set_list(VALID, id);
	}
	s.w.lcur = (u8)id;
	s.w.lmaybe = s.w.lnone = 0;
	s.w.ltold = (u8)id;
}

static void sync(int id, bool with_list)
{
	int a = answer(0), cid = a == ANS_P || a == ANS_Q ? rec[0].id[0] : 0;
	bool old = a == NEVER && s.w.oldwork && answer(1) == NEVER;

	if (cid == id && bad != NO_SKIP) {
		s.w.told = (u8)id;
	} else {
		int b = bad == SAME_BANK ? ANS_P : bad == NO_SKIP && cid == id ? a : a == ANS_P ? ANS_Q : ANS_P;
		if (old && bad != OLDWORK_KEPT && bad != OLDWORK_LATE) {
			old_list_not_valid();
		}
		if (bad == FILL_FIRST) {
			s.w.bank[b] = 0;
			cut_here();
		}
		if (!prepare(0)) {
			if (a != NEWERFMT && !(err[0][0] && err[0][1])) {
				wrong("no way to recover");
			}
			return;
		}
		if (a == NEWERFMT) {
			wrong("a newer format is overwritten");
		}
		if (bad != JOURNAL_KEPT) {
			cut_here();
			s.w.jbank = s.w.jid = 0;
		}
		s.w.bank[b] = 0;
		cut_here();
		s.w.bank[b] = (u8)id;
		if (bad == TOLD_EARLY) {
			s.w.told = (u8)id;
		}
		s.w.maybe = (u8)id;		// from here on the answer may be "not known yet"
		cut_here();
		decide(0, b, id);
		s.w.cur = (u8)id;
		s.w.maybe = 0;
		s.w.told = (u8)id;
		if (old && bad == OLDWORK_LATE) {
			cut_here();
			old_list_not_valid();
		}
	}
	cut_here();
	if (with_list) {
		sync_list(id);
	}
}

static void one_start(void)
{
	off = false;
	for (int i = 0; i < 4; i++) {
		int r = i / 2, x = i % 2;
		sector_t *q = &s.rec[r][x];
		int k = choose(q->n);
		now[r][x] = q->v[k];
		if (P.nand && k + 1 < q->n) {
			only(q, now[r][x]);
		}
		err[r][x] = false;
		render(r, x);
	}
	if (P.errors) {
		int k = choose(4);
		if (k) {
			err[P.list][0] = k & 1;
			err[P.list][1] = k >> 1;
			s.w.doubt = 1;
			if (P.cuts && ++s.cuts > P.cuts) {
				leave(PRUNE);
			}
		}
	}
	for (int r = 0; r < 2; r++) {
		decision_start(&rec[r], (uint32_t)r << 15);
		if (off) {
			leave(CUT);
		}
	}
	look();
	int a = answer(0);
	switch (choose(P.list ? 5 : 4)) {
	case 0:					// switched off
		return;
	case 1:					// an edit whose journal entry stays
		if (a == ANS_P || a == ANS_Q) {
			s.w.jbank = (u8)a;
			s.w.jid = s.w.bank[a];
		}
		return;
	case 2:					// a new sync, both parts
		s.w.told = s.w.ltold = 0;
		sync(200, P.list);
		break;
	case 3: {				// the last sync sent again
		int id = s.w.maybe ? s.w.maybe : s.w.cur;
		if (id <= 1) {
			return;
		}
		s.w.told = s.w.ltold = 0;
		sync(id, P.list);
		break;
	}
	default:				// the codeplug alone
		s.w.told = s.w.ltold = 0;
		sync(200, false);
		break;
	}
	if (!P.errors) {
		s.cuts = 0;
	}
	look();
}

// --- The search ---

static u8 *arena;			// every state found, one after the other: length, key
static size_t arena_len, arena_cap;
static struct { size_t key; int cuts, from; } *found;
static uint32_t nfound, cap_found, *table, ntable;

static uint32_t hash(const u8 *p, uint32_t n)
{
	uint64_t h = 14695981039346656037ull;
	while (n--) {
		h = (h ^ *p++) * 1099511628211ull;
	}
	return (uint32_t)(h ^ h >> 32);
}

static void *grow(void *p, size_t n)
{
	p = realloc(p, n);
	if (p == NULL) {
		abort();
	}
	return p;
}

static void visit(const u8 *k, uint32_t n, int cuts, int from)
{
	if (nfound * 2u >= ntable) {
		ntable = ntable ? ntable * 2u : 1u << 16;
		table = grow(table, ntable * sizeof(*table));
		memset(table, 0xFF, ntable * sizeof(*table));
		for (uint32_t i = 0; i < nfound; i++) {
			uint32_t len, h;
			memcpy(&len, arena + found[i].key, 4);
			for (h = hash(arena + found[i].key + 4, len); table[h % ntable] != ~0u; h++) {}
			table[h % ntable] = i;
		}
	}
	uint32_t h;
	for (h = hash(k, n); table[h % ntable] != ~0u; h++) {
		uint32_t i = table[h % ntable], len;
		memcpy(&len, arena + found[i].key, 4);
		if (len == n && memcmp(arena + found[i].key + 4, k, n) == 0) {
			if (found[i].cuts > cuts) {
				found[i].cuts = -cuts - 1;	// again, with fewer cuts behind it
				found[i].from = from;
			}
			return;
		}
	}
	table[h % ntable] = nfound;
	if (arena_len + n + 4u > arena_cap) {
		arena_cap = arena_cap * 2u + n + (1u << 20);
		arena = grow(arena, arena_cap);
	}
	if (nfound == cap_found) {
		cap_found = cap_found * 2u + 4096u;
		found = grow(found, cap_found * sizeof(*found));
	}
	memcpy(arena + arena_len, &n, 4);
	memcpy(arena + arena_len + 4, k, n);
	found[nfound].key = arena_len;
	found[nfound].cuts = -cuts - 1;			// below 0: not tried yet
	found[nfound].from = from;
	arena_len += n + 4u;
	nfound++;
}

static u8 names[256];
static int nnames;
static void name(u8 *v)
{
	if (names[*v] == 255) {
		names[*v] = (u8)nnames++;
	}
	*v = names[*v];
}

// States every start treats alike get one key: identities by first use, the entry numbers moved down together (never
// below 2), and the steps of a sector moved down in twos. Unless apart, a content without an entry is a blank one, as
// the record always wipes it before use
static uint32_t make_key(state_t *q, u8 *k)
{
	u8 *k0 = k, *ids[] = { &q->w.bank[1], &q->w.bank[2], &q->w.list, &q->w.jid, &q->w.cur, &q->w.maybe, &q->w.lcur,
			       &q->w.lmaybe, &q->w.told, &q->w.ltold };
	static sector_t o;

	memset(names, 255, sizeof(names));
	names[0] = 0;
	names[1] = 1;
	nnames = 2;
	for (unsigned i = 0; i < sizeof(ids) / sizeof(ids[0]); i++) {
		name(ids[i]);
	}
	for (int r = 0; r < 2; r++) {
		int lo = 99;
		for (int x = 0; x < 2; x++) {
			for (int i = 0; i < q->rec[r][x].n; i++) {
				int n = q->rec[r][x].v[i].num;
				lo = n && n < lo ? n : lo;
			}
		}
		for (int x = 0; x < 2; x++) {
			sector_t *t = &q->rec[r][x];
			bool sealed = true;
			int sl = 99, nl = 99;
			for (int i = 0; i < t->n; i++) {
				const content_t *c = &t->v[i];
				if (c->body == ENTRY) {
					sealed = sealed && c->seal;
					sl = high(c->steps) < sl ? high(c->steps) : sl;
				}
				if (c->note == ENTRY || c->body == ENTRY) {
					nl = high(c->nsteps) < nl ? high(c->nsteps) : nl;
				}
			}
			sl = sl < 3 ? 0 : (sl - 1) / 2 * 2;
			nl = nl < 3 ? 0 : (nl - 1) / 2 * 2;
			o.n = 0;
			for (int i = 0; i < t->n; i++) {
				content_t c = t->v[i];
				if (c.body == ENTRY) {
					int h = high(c.steps);
					c.steps = (uint16_t)(h ? 1 << (sealed ? 2 - h % 2 : h - sl) : 0);
				} else if (!apart && c.body != NEWER) {
					content_t w = blank;
					if (c.note == ENTRY) {
						w.note = c.note;
						w.nsteps = c.nsteps;
					}
					c = w;
				}
				if (c.num && lo > 2) {
					c.num = (u8)(c.num - (lo - 2));
				}
				name(&c.id);
				if (c.note == ENTRY || c.body == ENTRY) {
					int h = high(c.nsteps);
					c.nsteps = (uint16_t)(h ? 1 << (h - nl) : 0);
				} else if (!apart) {
					c.nsteps = 0;
				}
				if (!P.nand) {
					insert(&o, c);
				} else if (o.n == 0 || !same(&o.v[o.n - 1], &c)) {
					push(&o, c);
				}
			}
			copy(t, &o);
			memcpy(k, &t->n, sizeof(t->n));
			k += sizeof(t->n);
			memcpy(k, t->v, (size_t)t->n * sizeof(content_t));
			k += (size_t)t->n * sizeof(content_t);
		}
	}
	memcpy(k, &q->w, sizeof(q->w));
	return (uint32_t)(k + sizeof(q->w) - k0);
}

static void load_key(uint32_t i, state_t *q)
{
	const u8 *k = arena + found[i].key + 4;
	for (int j = 0; j < 4; j++) {
		sector_t *t = &q->rec[j / 2][j % 2];
		memcpy(&t->n, k, sizeof(t->n));
		k += sizeof(t->n);
		memcpy(t->v, k, (size_t)t->n * sizeof(content_t));
		k += (size_t)t->n * sizeof(content_t);
	}
	memcpy(&q->w, k, sizeof(q->w));
}

static void show(const state_t *q)
{
	static const char *const bodies[] = { "blank", "entry", "part", "junk", "zeros", "newer" };
	for (int i = 0; i < 4; i++) {
		const sector_t *t = &q->rec[i / 2][i % 2];
		printf("  %s %d:", i / 2 ? "list" : "codeplug", i % 2);
		for (int j = 0; j < t->n && j < 6; j++) {
			const content_t *c = &t->v[j];
			printf(" [%s n%u a%u #%u step %d%s note %s %d]", bodies[c->body], c->num, c->ans, c->id, high(c->steps),
			       c->seal ? " sealed" : "", bodies[c->note], high(c->nsteps));
		}
		printf(t->n > 6 ? " and %d more\n" : "\n", t->n - 6);
	}
	printf("  P=%u Q=%u list=%u in use=%u maybe=%u names=%u\n\n", q->w.bank[1], q->w.bank[2], q->w.list, q->w.cur,
	       q->w.maybe, q->w.lcur);
}

int main(int argc, char **argv)
{
	static state_t q;
	static u8 key[4 * MAXC * sizeof(content_t) + 256];
	const int nplans = (int)(sizeof(plans) / sizeof(plans[0]));
	unsigned long starts = 0;
	volatile int hit = -1;
	volatile bool again = true;

	if (argc != 5 || atoi(argv[1]) < 0 || atoi(argv[1]) >= nplans) {
		fprintf(stderr, "usage: decisionModelTest <plan 0..%d> <broken rule> <cut limit> <apart>\n", nplans - 1);
		return 2;
	}
	P = plans[atoi(argv[1])];
	bad = atoi(argv[2]);
	P.cuts = atoi(argv[3]) < 0 ? P.cuts : atoi(argv[3]);
	apart = atoi(argv[4]) != 0 || bad != KEPT;
	for (int i = 0; i < 4; i++) {
		only(&q.rec[i / 2][i % 2], P.foreign ? foreign : blank);
	}
	if (P.newer) {
		only(&q.rec[0][0], (content_t){ 2, 0, NEWER, 5, 9, 0, 1, BLANK });
	}
	q.w.bank[0] = q.w.cur = q.w.list = q.w.lcur = 1;
	q.w.oldwork = (u8)P.oldwork;
	visit(key, make_key(&q, key), 0, -1);
	while (again && hit < 0) {			// a state found again with fewer cuts is tried again
		again = false;
		for (volatile uint32_t i = 0; i < nfound && hit < 0; i++) {
			if (found[i].cuts >= 0) {
				continue;
			}
			again = true;
			found[i].cuts = -found[i].cuts - 1;
			static state_t from;
			load_key(i, &from);
			from.cuts = (u8)found[i].cuts;
			npick = 0;
			do {
				copy_state(&s, &from);
				at = 0;
				starts++;
				int how = setjmp(out);
				if (how == 0) {
					one_start();
				}
				if (how == FAULT) {
					hit = (int)i;
					break;
				}
				bool go = how != PRUNE && !(how == CUT && P.cuts && ++s.cuts > P.cuts);
				if (go) {
					visit(key, make_key(&s, key), s.cuts, (int)i);
				}
				npick = at;
				while (npick > 0 && pick[npick - 1] + 1 >= lim[npick - 1]) {
					npick--;
				}
				if (npick > 0) {
					pick[npick - 1]++;
				}
			} while (npick > 0);
		}
	}
	printf("%s: %u states, %lu starts, %s\n", P.name, nfound, starts, hit < 0 ? "no fault" : fault);
	if (hit >= 0 && getenv("TRACE") != NULL) {
		for (int i = hit; i >= 0; i = found[i].from) {
			load_key((uint32_t)i, &q);
			show(&q);
		}
	}
	return hit < 0 ? 0 : 1;
}
