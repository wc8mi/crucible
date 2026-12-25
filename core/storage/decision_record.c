// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The decision record (decision_record.h). A write that a power cut interrupts may read as old or as new, and differently
// at each start, so nothing here is believed until it was written to the end: docs/spec/decision-record.md 3 has the
// order of the writes and why.
#include <string.h>
#include "storage/decision_record.h"
#include "storage/storage.h"

#define MAGIC		0x43444643u	// "CFDC"
#define NOTE_MAGIC	0x4E444643u	// "CFDN"
#define FORMAT		1u
#define STEPS		64u		// a byte each, programmed to 0
#define BODY_LEN	32u		// magic, format, answer, 0, 0, number, identity, CRC-32
#define BODY_CRC	(BODY_LEN - 4u)
#define NOTE_LEN	8u		// magic, CRC-32
#define SEAL_LEN	4u
// Offsets in a unit
#define AT_STEP		64u
#define AT_SEAL		128u
#define AT_NOTE		256u
#define AT_NSTEP	320u
// A note above this step moves to the other unit before it is canceled. So the steps above it only ever say "raised", and
// the word never fills up, however often a recovery is cut
#define NOTE_MOVE	(STEPS - 8u)
#define NOTE_TOP	(STEPS - 1u)

typedef struct {
	bool readable;
	bool valid, newer, sealed;	// the entry
	bool note;
	uint8_t step, nstep;		// the highest step written, 0 for none
	uint32_t number;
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

// Program and read back
static bool put(uint32_t a, const void *p, uint32_t n)
{
	uint8_t b[BODY_LEN];
	return board.flash->write(a, p, n) && board.flash->read(a, b, n) && memcmp(b, p, n) == 0;
}

static bool highest(uint32_t word, uint8_t *out)
{
	uint8_t b[STEPS], n = STEPS;
	if (!board.flash->read(word, b, sizeof(b))) {
		return false;
	}
	while (n > 0 && b[n - 1u] != 0) {
		n--;
	}
	*out = n;
	return true;
}

static void note_body(uint8_t b[NOTE_LEN])
{
	put32(b, NOTE_MAGIC);
	put32(b + 4, storage_crc32(0, b, 4));
}

static bool raised(const unit_t *s)
{
	return s->note && (s->nstep & 1u);
}

static void load(const decision_t *d, unsigned u, unit_t *s)
{
	uint32_t a = unit_addr(d, u);
	uint8_t note[NOTE_LEN], want[NOTE_LEN], seal[SEAL_LEN];

	memset(s, 0, sizeof(*s));
	if (!board.flash->read(a, s->body, BODY_LEN) || !highest(a + AT_STEP, &s->step) ||
	    !board.flash->read(a + AT_SEAL, seal, SEAL_LEN) || !board.flash->read(a + AT_NOTE, note, NOTE_LEN) ||
	    !highest(a + AT_NSTEP, &s->nstep)) {
		return;
	}
	s->readable = true;
	note_body(want);
	s->note = memcmp(note, want, NOTE_LEN) == 0;
	s->sealed = memcmp(seal, zeros, SEAL_LEN) == 0;
	if (get32(s->body) == MAGIC && get32(s->body + BODY_CRC) == storage_crc32(0, s->body, BODY_CRC)) {
		s->newer = s->body[4] > FORMAT;
		s->valid = !s->newer;
		s->number = get32(&s->body[8]);
	}
}

// Step h, from 1
static bool step(uint32_t word, unsigned h)
{
	return h != 0 && h <= STEPS && put(word + h - 1u, zeros, 1);
}

// Make the step that was read certain: that one again, then the one two above it, which means the same and lies above
// anything a cut may have left. The top step has nothing above it. False when the word is full, after some 30 cuts in a
// row at this one place
static bool firm(uint32_t word, unsigned h)
{
	return (h == 0 || step(word, h)) && (h == STEPS || step(word, h + 2u));
}

static bool settle(uint32_t a, const unit_t *s)
{
	return !s->valid || s->sealed || (firm(a + AT_STEP, s->step) && put(a + AT_SEAL, zeros, SEAL_LEN));
}

static void evaluate(decision_t *d, const unit_t s[2])
{
	int live = -1;

	if (s[0].newer || s[1].newer) {
		d->state = DECISION_NEWER;
		return;
	}
	d->state = DECISION_UNKNOWN;
	for (unsigned u = 0; u < 2; u++) {
		if (!s[u].readable || raised(&s[u])) {
			return;
		}
		if (s[u].valid && (s[u].step & 1u)) {
			if (live >= 0 && s[u].number == s[live].number) {
				return;
			}
			if (live < 0 || s[u].number > s[live].number) {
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
	d->number = s[live].number;
	d->answer = s[live].body[5];
	memcpy(d->id, &s[live].body[12], DECISION_ID_LEN);
}

void decision_start(decision_t *d, uint32_t base)
{
	unit_t s[2];

	memset(d, 0, sizeof(*d));
	d->base = base;
	storage_lock();
	load(d, 0, &s[0]);
	load(d, 1, &s[1]);
	for (unsigned u = 0; u < 2 && !s[0].newer && !s[1].newer; u++) {
		if (s[u].valid && !s[u].sealed) {
			if (settle(unit_addr(d, u), &s[u])) {
				load(d, u, &s[u]);
			} else {
				s[u].readable = false;		// what it reads as can still change
			}
		}
	}
	evaluate(d, s);
	storage_unlock();
}

// Erase a unit. A cut erase may leave any bits, so the bodies are zeros before it begins, and a canceled note is certain
// before its body is touched: neither can come back. blind: a unit that can't be read, only while the note on the other
// unit is raised, so whatever a cut leaves here isn't used
static bool wipe(const decision_t *d, unsigned u, bool blind)
{
	uint32_t a = unit_addr(d, u);
	unit_t s;

	load(d, u, &s);
	if (!s.readable) {
		if (!blind) {
			return false;
		}
		// Flash that can't be read may refuse the zeros and still take the erase
		(void)board.flash->write(a, zeros, BODY_LEN);
		(void)board.flash->write(a + AT_NOTE, zeros, NOTE_LEN);
	} else if ((s.note && !raised(&s) && !firm(a + AT_NSTEP, s.nstep)) || !put(a, zeros, BODY_LEN) ||
		   !put(a + AT_NOTE, zeros, NOTE_LEN)) {
		return false;
	}
	if (!board.flash->erase(a)) {
		return false;
	}
	load(d, u, &s);
	return s.readable && !s.sealed && s.step == 0 && s.nstep == 0;
}

// Make the note raised from step h, whatever a cut left above it
static bool firm_note(uint32_t word, unsigned h)
{
	if (h & 1u) {
		return h == NOTE_TOP ? step(word, h) : firm(word, h);
	}
	return h + 3u <= NOTE_TOP ? firm(word, h) && step(word, h + 3u) :
				   h < NOTE_TOP && step(word, h) && step(word, NOTE_TOP);
}

// The note "cannot be trusted" on unit u, certain whatever a cut left there. An entry that is settled stays next to it
static bool raise_note(const decision_t *d, unsigned u)
{
	uint32_t a = unit_addr(d, u);
	uint8_t note[NOTE_LEN];
	unit_t s;

	load(d, u, &s);
	if (!s.valid && !(raised(&s) ? put(a, zeros, BODY_LEN) : wipe(d, u, false))) {
		return false;		// half an entry must not come back above the next one
	}
	load(d, u, &s);
	note_body(note);
	return s.readable && put(a + AT_NOTE, note, NOTE_LEN) && firm_note(a + AT_NSTEP, s.nstep) &&
	       (!s.valid || s.sealed || put(a, zeros, BODY_LEN));	// an entry whose steps are full can't be settled
}

bool decision_prepare(decision_t *d)
{
	unit_t s[2];
	bool ok = false, any;

	d->ready = false;
	if (d->failed || d->state == DECISION_NEWER) {
		return false;
	}
	storage_lock();
	load(d, 0, &s[0]);
	load(d, 1, &s[1]);
	any = s[0].readable || s[1].readable;
	if (d->state == DECISION_MADE) {
		// A recovery cut while it raised its note must not say "cannot tell" once this sync is done
		const unit_t *l = &s[d->live];
		d->target = (uint8_t)(1u - d->live);
		ok = l->readable && (!l->note || l->nstep > NOTE_MOVE || firm(unit_addr(d, d->live) + AT_NSTEP, l->nstep)) &&
		     wipe(d, d->target, false);
	} else if (d->state == DECISION_NONE) {
		// Both, so that nothing older firmware looks for stays in either
		d->target = 1u;
		ok = wipe(d, 0, false) && wipe(d, 1, false);
	} else if (any && !s[0].newer && !s[1].newer) {
		// The other unit takes the entry, with a number above anything seen
		unsigned o = !s[0].readable || (s[1].readable && raised(&s[1])) ? 1u : 0u;
		for (unsigned u = 0; u < 2; u++) {
			if (s[u].valid && s[u].number > d->number) {
				d->number = s[u].number;
			}
		}
		d->target = (uint8_t)(1u - o);
		ok = raise_note(d, o) && wipe(d, d->target, true);
		load(d, o, &s[o]);
		if (ok && s[o].nstep > NOTE_MOVE) {
			d->target = (uint8_t)o;
			ok = raise_note(d, 1u - o) && wipe(d, d->target, true);
		}
	}
	storage_unlock();
	d->ready = ok;
	d->failed = !ok && any;
	return ok;
}

bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN])
{
	uint32_t a = unit_addr(d, d->target), other = unit_addr(d, 1u - d->target) + AT_NSTEP;
	uint8_t b[BODY_LEN] = { 0 }, h;

	if (!d->ready || d->failed) {
		return false;
	}
	put32(b, MAGIC);
	b[4] = FORMAT;
	b[5] = answer;
	put32(&b[8], d->number + 1u);
	memcpy(&b[12], id, DECISION_ID_LEN);
	put32(&b[BODY_CRC], storage_crc32(0, b, BODY_CRC));
	storage_lock();
	bool ok = put(a, b, BODY_LEN) && step(a + AT_STEP, 1) && put(a + AT_SEAL, zeros, SEAL_LEN);
	if (ok && d->state == DECISION_UNKNOWN) {
		ok = highest(other, &h) && step(other, h + 1u);		// cancel the note: the last act of a recovery
	}
	storage_unlock();
	d->failed = !ok;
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
