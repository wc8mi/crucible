// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include <string.h>
#include "config.h"
#include "storage/decision_record.h"
#include "storage/storage.h"

#if CONFIG_CODEPLUG_SYNC

#define MAGIC		0x43444643u	// "CFDC"
#define NOTE_MAGIC	0x4E444643u	// "CFDN"
#define FORMAT		1u
#define STEPS		64u		// a byte each, programmed to 0
#define BODY_LEN	32u		// magic, format, answer, 0, 0, number, identity, CRC-32
#define BODY_CRC	(BODY_LEN - 4u)
#define AT_STEP		64u
#define AT_SEAL		128u
#define AT_NOTE		256u		// magic, CRC-32
#define AT_NSTEP	320u
#define NOTE_LEN	8u

typedef struct {
	bool readable, valid, newer, sealed, note;
	uint8_t step, nstep;		// the highest one written, 0: none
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

static bool highest(uint32_t a, uint8_t *out)
{
	uint8_t b[STEPS];
	unsigned n = STEPS;
	if (!board.flash->read(a, b, sizeof(b))) {
		return false;
	}
	while (n > 0 && b[n - 1u] != 0) {
		n--;
	}
	*out = (uint8_t)n;
	return true;
}

static void note_body(uint8_t b[NOTE_LEN])
{
	put32(b, NOTE_MAGIC);
	put32(b + 4, storage_crc32(0, b, 4));
}

static void load(const decision_t *d, unsigned u, unit_t *s)
{
	uint32_t a = unit_addr(d, u);
	uint8_t n[NOTE_LEN], want[NOTE_LEN], seal[4];

	memset(s, 0, sizeof(*s));
	s->readable = board.flash->read(a, s->body, BODY_LEN) && highest(a + AT_STEP, &s->step) &&
		      board.flash->read(a + AT_SEAL, seal, 4) && board.flash->read(a + AT_NOTE, n, NOTE_LEN) &&
		      highest(a + AT_NSTEP, &s->nstep);
	if (!s->readable) {
		return;
	}
	note_body(want);
	s->note = memcmp(n, want, NOTE_LEN) == 0;
	s->sealed = get32(seal) == 0;
	if (get32(s->body) == MAGIC && get32(s->body + BODY_CRC) == storage_crc32(0, s->body, BODY_CRC)) {
		s->valid = s->body[4] <= FORMAT;
		s->newer = !s->valid;
	}
}

// Step h (from 1): its byte to 0. The word is full after about 30 cuts in a row at this one place
static bool step(uint32_t word, unsigned h)
{
	return h != 0 && h <= STEPS && put(word + h - 1u, zeros, 1);
}

// The step as read again, then the one two above it, which means the same: nothing below can change the answer
static bool firm(uint32_t word, unsigned h)
{
	return (h == 0 || step(word, h)) && step(word, h + 2u);
}

static bool settle(const decision_t *d, unsigned u, const unit_t *s)
{
	uint32_t a = unit_addr(d, u);
	return !s->valid || s->sealed || (firm(a + AT_STEP, s->step) && put(a + AT_SEAL, zeros, 4));
}

static void evaluate(decision_t *d, const unit_t s[2])
{
	int live = -1;

	d->state = DECISION_NONE;
	for (unsigned u = 0; u < 2; u++) {
		if (s[u].newer) {
			d->state = DECISION_NEWER;
			return;
		}
	}
	for (unsigned u = 0; u < 2; u++) {
		if (!s[u].readable || (s[u].note && (s[u].nstep & 1u))) {
			d->state = DECISION_UNKNOWN;
			return;
		}
		if (!s[u].valid || (s[u].step & 1u) == 0) {
			continue;
		}
		uint32_t n = get32(&s[u].body[8]);
		if (live >= 0 && n == d->number) {
			d->state = DECISION_UNKNOWN;
			return;
		}
		if (live < 0 || n > d->number) {
			live = (int)u;
			d->number = n;
			d->answer = s[u].body[5];
			memcpy(d->id, &s[u].body[12], DECISION_ID_LEN);
		}
	}
	if (live >= 0) {
		d->live = (uint8_t)live;
		d->state = DECISION_MADE;
	}
}

void decision_start(decision_t *d, uint32_t base)
{
	unit_t s[2];

	memset(d, 0, sizeof(*d));
	d->base = base;
	storage_lock();
	for (unsigned u = 0; u < 2; u++) {
		load(d, u, &s[u]);
		if (s[u].readable && !settle(d, u, &s[u])) {
			s[u].readable = false;		// not settled: its reading can still change
		} else if (s[u].valid && !s[u].sealed) {
			load(d, u, &s[u]);
		}
	}
	evaluate(d, s);
	storage_unlock();
}

// Zeros over both bodies before the erase: a unit whose erase was cut can't bring its entry or its note back
static bool wipe(const decision_t *d, unsigned u)
{
	uint32_t a = unit_addr(d, u);
	unit_t s;

	load(d, u, &s);
	if (s.note && (s.nstep & 1u) == 0 && !firm(a + AT_NSTEP, s.nstep)) {
		return false;
	}
	return board.flash->write(a, zeros, BODY_LEN) && board.flash->write(a + AT_NOTE, zeros, NOTE_LEN) &&
	       put(a, zeros, BODY_LEN) && put(a + AT_NOTE, zeros, NOTE_LEN) && board.flash->erase(a);
}

static bool raise_note(const decision_t *d, unsigned u)
{
	uint32_t a = unit_addr(d, u), w = a + AT_NSTEP;
	uint8_t n[NOTE_LEN];
	unit_t s;

	load(d, u, &s);
	bool noted = s.note && (s.nstep & 1u);
	if (!s.valid) {
		if (!(noted ? put(a, zeros, BODY_LEN) : wipe(d, u))) {
			return false;
		}
		load(d, u, &s);
	}
	note_body(n);
	return s.readable && put(a + AT_NOTE, n, NOTE_LEN) && firm(w, s.nstep) &&
	       ((s.nstep & 1u) || step(w, s.nstep + 3u));
}

bool decision_prepare(decision_t *d)
{
	unit_t s[2];
	bool ok;

	storage_lock();
	load(d, 0, &s[0]);
	load(d, 1, &s[1]);
	d->noted = false;
	if (d->state == DECISION_NEWER || (!s[0].readable && !s[1].readable)) {
		ok = false;
	} else if (d->state == DECISION_UNKNOWN) {
		unsigned o = !s[0].readable ? 1u : !s[1].readable ? 0u : s[0].note && (s[0].nstep & 1u) ? 0u : 1u;
		d->target = (uint8_t)(1u - o);
		for (unsigned u = 0; u < 2; u++) {	// the new number is above anything either unit shows
			uint32_t n = s[u].valid ? get32(&s[u].body[8]) : 0;
			d->number = n > d->number ? n : d->number;
		}
		ok = raise_note(d, o) && wipe(d, d->target);
		d->noted = true;
	} else {
		d->target = (uint8_t)(d->state == DECISION_MADE ? 1u - d->live : 0u);
		ok = wipe(d, d->target) && (d->state == DECISION_MADE || wipe(d, 1));
	}
	storage_unlock();
	return ok;
}

bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN])
{
	uint32_t a = unit_addr(d, d->target), o = unit_addr(d, 1u - d->target) + AT_NSTEP;
	uint8_t b[BODY_LEN] = { 0 }, h;

	put32(b, MAGIC);
	b[4] = FORMAT;
	b[5] = answer;
	put32(&b[8], d->number + 1u);
	memcpy(&b[12], id, DECISION_ID_LEN);
	put32(&b[BODY_CRC], storage_crc32(0, b, BODY_CRC));
	storage_lock();
	bool ok = put(a, b, BODY_LEN) && step(a + AT_STEP, 1) && put(a + AT_SEAL, zeros, 4) &&
		  (!d->noted || (highest(o, &h) && step(o, h + 1u)));
	if (ok) {
		d->state = DECISION_MADE;
		d->live = d->target;
		d->number++;
		d->answer = answer;
		memcpy(d->id, id, DECISION_ID_LEN);
	}
	storage_unlock();
	return ok;
}

#endif
