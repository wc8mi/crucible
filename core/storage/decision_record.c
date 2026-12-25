// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The decision record (decision_record.h). Each unit is a list of entries, and the last one that counts speaks for the
// unit. An entry is an answer, or "cannot tell". "Cannot tell" beats whatever the other unit holds, and only a later
// entry in its own unit ends it. A write that a power cut interrupts may read as old or as new, and differently at each
// start, so nothing here is believed until it was written to the end (docs/spec/decision-record.md 3).
#include <string.h>
#include "storage/decision_record.h"
#include "storage/storage.h"

#define MAGIC		0x43444643u	// "CFDC"
#define FORMAT		1u
#define SLOTS		32u		// entries in a unit
#define SLOT_LEN	(STORAGE_SECTOR / SLOTS)
#define STEPS		64u		// a byte each, programmed to 0. The highest one says: odd, the entry counts
#define BODY_LEN	32u		// magic, format, answer, kind, 0, number, identity, CRC-32
#define BODY_CRC	(BODY_LEN - 4u)
#define SEAL_LEN	4u
// Offsets in an entry
#define AT_SEAL		32u
#define AT_STEP		64u
enum { KIND_ANSWER, KIND_CANNOT_TELL };

typedef struct {
	bool ok;		// every read succeeded
	bool newer;		// written by newer firmware: found before any read failed
	bool counts;		// body holds the last entry that counts
	bool unsure;		// an entry above it can't be settled
	uint8_t next;		// the first slot above every used one
	uint8_t body[BODY_LEN];
} unit_t;

static const uint8_t zeros[BODY_LEN];

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++) {
		p[i] = (uint8_t)(v >> (8u * i));
	}
}

static uint32_t unit_addr(const decision_t *d, unsigned u)
{
	return d->base + u * STORAGE_SECTOR;
}

// Flash that replaces a whole unit at once has a layer below it. Until that layer has finished its start step, a unit whose
// write was cut may be the old one now and the new one at the next start, and nothing written here could end that. A save
// that fails makes it so again until the next start, so this is asked after every change and never remembered
static bool dependable(void)
{
	return board.flash->replace == NULL || (board.flash->settled != NULL && board.flash->settled());
}

// No answer, and no write, until the next start
static bool lost(decision_t *d)
{
	if (dependable()) {
		return false;
	}
	d->state = DECISION_UNKNOWN;
	d->failed = true;
	return true;
}

// Program and read back
static bool put(uint32_t a, const void *p, uint32_t n)
{
	uint8_t b[BODY_LEN];
	return board.flash->write(a, p, n) && board.flash->read(a, b, n) && memcmp(b, p, n) == 0 && dependable();
}

static bool blank(const uint8_t *p, uint32_t n)
{
	while (n > 0 && p[n - 1u] == 0xFFu) {
		n--;
	}
	return n == 0;
}

// Step h, from 1
static bool step(uint32_t a, unsigned h)
{
	return h == 0 || put(a + AT_STEP + h - 1u, zeros, 1);
}

// Make the step that was read certain: that one again, then the one two above it, which means the same and lies above
// anything a cut may have left. The top step has nothing above it
static bool settle(uint32_t a, unsigned h)
{
	return step(a, h) && (h == STEPS || step(a, h + 2u)) && put(a + AT_SEAL, zeros, SEAL_LEN);
}

static void load(const decision_t *d, unsigned u, unit_t *s, bool settling)
{
	uint8_t b[BODY_LEN], steps[STEPS], seal[SEAL_LEN];
	bool bad = false;

	memset(s, 0, sizeof(*s));
	for (unsigned i = 0; i < SLOTS; i++) {
		uint32_t a = unit_addr(d, u) + i * SLOT_LEN;
		unsigned h = STEPS;
		bool valid, sure;

		if (!board.flash->read(a, b, BODY_LEN)) {
			bad = true;
			continue;
		}
		valid = get32(b) == MAGIC && get32(b + BODY_CRC) == storage_crc32(0, b, BODY_CRC);
		if (valid && b[4] > FORMAT) {
			s->newer = true;	// no read error before or after may hide it
			return;
		}
		if (valid && (b[4] != FORMAT || b[6] > KIND_CANNOT_TELL || b[7] != 0)) {
			s->unsure = true;	// nobody writes this: no guess about what it means
			s->next = (uint8_t)(i + 1u);
			continue;
		}
		if (bad || !board.flash->read(a + AT_STEP, steps, STEPS) || !board.flash->read(a + AT_SEAL, seal, SEAL_LEN)) {
			bad = true;
			continue;
		}
		if (!blank(b, BODY_LEN) || !blank(steps, STEPS) || !blank(seal, SEAL_LEN)) {
			s->next = (uint8_t)(i + 1u);
		}
		if (!valid) {
			continue;
		}
		while (h > 0 && steps[h - 1u] != 0) {
			h--;
		}
		sure = memcmp(seal, zeros, SEAL_LEN) == 0;
		if (!sure && settling && h != STEPS - 1u) {	// that step has none two above it
			if (!settle(a, h)) {
				bad = true;
				continue;
			}
			sure = true;
		}
		if (!sure) {
			s->unsure = true;
		} else if (h & 1u) {
			s->unsure = false;
			s->counts = true;
			memcpy(s->body, b, BODY_LEN);
		}
	}
	s->ok = !bad;
}

static bool cannot_tell(const unit_t *s)
{
	return s->counts && !s->unsure && s->body[6] == KIND_CANNOT_TELL;
}

static void evaluate(decision_t *d, const unit_t s[2])
{
	int live = -1;

	d->state = DECISION_UNKNOWN;
	for (unsigned u = 0; u < 2; u++) {
		uint32_t n = get32(&s[u].body[8]);
		if (!s[u].ok || s[u].unsure || cannot_tell(&s[u]) || (s[u].counts && n == UINT32_MAX)) {
			return;		// nothing is above the last number: a recovery starts again at 1
		}
		if (s[u].counts) {
			if (live >= 0 && n == get32(&s[live].body[8])) {
				return;
			}
			if (live < 0 || n > get32(&s[live].body[8])) {
				live = (int)u;
			}
		}
	}
	if (live < 0) {
		d->state = DECISION_NONE;
		return;
	}
	d->state = DECISION_MADE;
	d->live = (uint8_t)live;
	d->number = get32(&s[live].body[8]);
	d->answer = s[live].body[5];
	memcpy(d->id, &s[live].body[12], DECISION_ID_LEN);
}

void decision_start(decision_t *d, uint32_t base)
{
	unit_t s[2];

	memset(d, 0, sizeof(*d));
	d->base = base;
	if (board.flash == NULL || board.flash->erase_size != STORAGE_SECTOR || base % STORAGE_SECTOR != 0 ||
	    board.flash->size < 2u * STORAGE_SECTOR || base > board.flash->size - 2u * STORAGE_SECTOR) {
		d->state = DECISION_UNKNOWN;
		d->failed = true;
		return;
	}
	storage_lock();
	if (lost(d)) {
		storage_unlock();
		return;
	}
	load(d, 0, &s[0], false);
	load(d, 1, &s[1], false);
	if (s[0].newer || s[1].newer) {
		d->state = DECISION_NEWER;
	} else {
		for (unsigned u = 0; u < 2 && dependable(); u++) {
			if (s[u].ok) {
				load(d, u, &s[u], true);
			}
			d->settled[u] = s[u].ok;
		}
		evaluate(d, s);
	}
	lost(d);
	storage_unlock();
}

// Erase a unit. A cut erase of NOR flash may leave any bits, so every body is zeros for certain before it begins. Flash
// that replaces a whole unit at once keeps the old content or the new: it needs no zeros, and an unreadable unit can be
// erased too
static bool wipe(const decision_t *d, unsigned u)
{
	uint32_t a = unit_addr(d, u);
	bool whole = board.flash->replace != NULL;
	unit_t s;

	load(d, u, &s, false);
	if (s.newer || (!s.ok && !whole)) {
		return false;
	}
	for (unsigned i = 0; !whole && i < SLOTS; i++) {
		if (!put(a + i * SLOT_LEN, zeros, BODY_LEN)) {
			return false;
		}
	}
	if (!board.flash->erase(a) || !dependable()) {
		return false;
	}
	load(d, u, &s, false);
	return s.ok && s.next == 0;
}

static void finish_body(uint8_t b[BODY_LEN])
{
	put32(b, MAGIC);
	b[4] = FORMAT;
	put32(&b[BODY_CRC], storage_crc32(0, b, BODY_CRC));
}

static bool append(const decision_t *d, unsigned u, unsigned slot, const uint8_t b[BODY_LEN])
{
	uint32_t a = unit_addr(d, u) + slot * SLOT_LEN;
	return put(a, b, BODY_LEN) && step(a, 1) && put(a + AT_SEAL, zeros, SEAL_LEN);
}

// Always the same bytes. A place that reads blank may still hold a cut entry: put() reads back what this one became
static void cannot_tell_body(uint8_t b[BODY_LEN])
{
	memset(b, 0, BODY_LEN);
	b[6] = KIND_CANNOT_TELL;
	finish_body(b);
}

static bool append_cannot_tell(const decision_t *d, unsigned u, unsigned slot)
{
	uint8_t b[BODY_LEN];
	cannot_tell_body(b);
	return append(d, u, slot, b);
}

// Raise "cannot tell" on unit k, a new entry each time: one that is there already may be half wiped, and look whole at this
// start only. When the list is full, after some 30 cut recoveries in a row: flash that replaces a unit at once starts it
// again. A cut there leaves the old list or the new one, and the layer fixes which at the next start (dependable). On NOR
// the entry there is certain when the other unit has none, for a unit is wiped only with one on the other
static bool raise_unit(const decision_t *d, unsigned k, const unit_t *s, const unit_t *other)
{
	bool empty = !s->counts && !s->unsure;

	if (empty || s->next < SLOTS) {
		return (!empty || wipe(d, k)) && append_cannot_tell(d, k, empty ? 0 : s->next);
	}
	if (board.flash->replace == NULL) {
		return cannot_tell(s) && other->ok && !cannot_tell(other);
	}
	uint8_t *b = storage_buffer_acquire();
	if (b == NULL) {
		return false;
	}
	memset(b, 0xFF, STORAGE_SECTOR);
	cannot_tell_body(b);
	b[AT_STEP] = 0;
	memset(b + AT_SEAL, 0, SEAL_LEN);
	bool ok = board.flash->replace(unit_addr(d, k), b) && dependable();
	for (uint32_t i = 0; ok && i < STORAGE_SECTOR; i += BODY_LEN) {		// before the other unit is wiped
		uint8_t is[BODY_LEN];
		ok = board.flash->read(unit_addr(d, k) + i, is, BODY_LEN) && memcmp(is, b + i, BODY_LEN) == 0;
	}
	storage_buffer_release();
	return ok;
}

// Unit k is kept, x may be anything. In the end x holds "cannot tell", with a clean place above it, and k is blank
static bool recover(decision_t *d, const unit_t s[2])
{
	unsigned k = 0, x;
	bool c0 = cannot_tell(&s[0]), c1 = cannot_tell(&s[1]);

	if (d->settled[1] && (!d->settled[0] || (c1 && !c0) || (c1 == c0 && s[1].next < s[0].next))) {
		k = 1;
	}
	x = 1u - k;

	if (!d->settled[k] || !s[k].ok || (!s[x].ok && board.flash->replace == NULL)) {
		return false;
	}
	d->target = (uint8_t)x;
	d->slot = 1;
	d->settled[x] = raise_unit(d, k, &s[k], &s[x]) && wipe(d, x) && append_cannot_tell(d, x, 0);
	return d->settled[x] && wipe(d, k);
}

static bool make_room(decision_t *d)
{
	unit_t s[2];

	if (d->number >= UINT32_MAX - 1u) {	// an entry with the last number would not count
		return false;
	}
	load(d, 0, &s[0], false);
	load(d, 1, &s[1], false);
	if (s[0].newer || s[1].newer) {
		d->state = DECISION_NEWER;
		return false;
	}
	if (d->state == DECISION_UNKNOWN) {
		return recover(d, s);
	}
	// With no decision yet both, so that nothing older firmware looks for stays in either
	d->target = d->state == DECISION_MADE ? (uint8_t)(1u - d->live) : 1u;
	d->slot = 0;
	return (d->state == DECISION_MADE ? s[d->live].ok : wipe(d, 0)) && wipe(d, d->target);
}

bool decision_prepare(decision_t *d)
{
	if (d->failed || d->state == DECISION_NEWER) {
		return false;		// ready stays: a write that failed may have landed
	}
	storage_lock();
	bool ok = !lost(d) && make_room(d);
	d->failed = !ok;
	ok = !lost(d) && ok;
	d->ready = ok;
	storage_unlock();
	return ok;
}

bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN])
{
	uint8_t b[BODY_LEN] = { [5] = answer };

	if (!d->ready || d->failed) {
		return false;
	}
	put32(&b[8], d->number + 1u);
	memcpy(&b[12], id, DECISION_ID_LEN);
	finish_body(b);
	storage_lock();
	if (lost(d)) {			// while the caller stored what the answer names
		d->ready = false;
		storage_unlock();
		return false;
	}
	bool ok = append(d, d->target, d->slot, b);
	d->failed = !ok;
	ok = !lost(d) && ok;
	storage_unlock();
	if (ok) {
		d->ready = false;
		d->state = DECISION_MADE;
		d->live = d->target;
		d->number++;
		d->answer = answer;
		memcpy(d->id, id, DECISION_ID_LEN);
	}
	return ok;
}
