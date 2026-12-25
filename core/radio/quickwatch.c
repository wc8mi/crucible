// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch five fixed slots (quickwatch.h, ADR 015). Pin/unpin without compacting; pack keeps slot numbers.
#include "config.h"
#if CONFIG_QUICK_WATCH
#include <string.h>
#include "radio/quickwatch.h"

void quickwatch_clear(quickwatch_t *qw)
{
	memset(qw, 0, sizeof(*qw));
}

uint8_t quickwatch_count(const quickwatch_t *qw)
{
	return qw->count;
}

bool quickwatch_slot_filled(const quickwatch_t *qw, uint8_t index)
{
	return qw != NULL && index < QUICKWATCH_MAX && qw->pin[index].kind != QUICKWATCH_EMPTY;
}

int quickwatch_lowest_free(const quickwatch_t *qw)
{
	if (qw == NULL) {
		return -1;
	}
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw->pin[i].kind == QUICKWATCH_EMPTY) {
			return (int)i;
		}
	}
	return -1;
}

int quickwatch_first_filled(const quickwatch_t *qw, uint8_t from)
{
	if (qw == NULL || qw->count == 0) {
		return -1;
	}
	uint8_t start = from < QUICKWATCH_MAX ? from : 0;
	for (uint8_t n = 0; n < QUICKWATCH_MAX; n++) {
		uint8_t i = (uint8_t)((start + n) % QUICKWATCH_MAX);
		if (qw->pin[i].kind != QUICKWATCH_EMPTY) {
			return (int)i;
		}
	}
	return -1;
}

int quickwatch_find_channel(const quickwatch_t *qw, uint16_t number)
{
	if (number == 0) {
		return -1;
	}
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw->pin[i].kind == QUICKWATCH_CHANNEL && qw->pin[i].number == number) {
			return (int)i;
		}
	}
	return -1;
}

int quickwatch_find_vfo(const quickwatch_t *qw, uint32_t rx_hz)
{
	if (rx_hz == 0) {
		return -1;
	}
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw->pin[i].kind == QUICKWATCH_VFO && qw->pin[i].rx_hz == rx_hz) {
			return (int)i;
		}
	}
	return -1;
}

static void clear_sig(quickwatch_signal_t *s)
{
	memset(s, 0, sizeof(*s));
}

static void recount(quickwatch_t *qw)
{
	uint8_t n = 0;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw->pin[i].kind != QUICKWATCH_EMPTY) {
			n++;
		}
	}
	qw->count = n;
}

static void fix_indices_after_clear(quickwatch_t *qw, uint8_t cleared)
{
	int next = quickwatch_first_filled(qw, (uint8_t)((cleared + 1u) % QUICKWATCH_MAX));
	if (next < 0) {
		qw->at = 0;
		qw->ptt_at = 0;
		qw->reply_at = 0;
		qw->skip_at = 0;
		qw->held = false;
		return;
	}
	uint8_t n = (uint8_t)next;
	if (qw->at == cleared) {
		qw->at = n;
	}
	if (qw->ptt_at == cleared) {
		qw->ptt_at = n;
		qw->held = false;	// Clear slot releases Hold (ADR D4)
	}
	if (qw->reply_at == cleared) {
		qw->reply_at = n;
	}
	if (qw->skip_at == cleared) {
		qw->skip_at = n;
	}
}

int quickwatch_set_channel(quickwatch_t *qw, uint8_t slot, uint16_t zone, uint16_t pos, uint16_t number)
{
	if (qw == NULL || slot >= QUICKWATCH_MAX || number == 0) {
		return -1;
	}
	int dup = quickwatch_find_channel(qw, number);
	if (dup >= 0 && (uint8_t)dup != slot) {
		return -1;
	}
	bool was = qw->pin[slot].kind != QUICKWATCH_EMPTY;
	qw->pin[slot] = (quickwatch_pin_t){
		.kind = QUICKWATCH_CHANNEL,
		.zone = zone,
		.pos = pos,
		.number = number,
	};
	if (!was) {
		clear_sig(&qw->sig[slot]);
	}
	recount(qw);
	return (int)slot;
}

int quickwatch_set_vfo(quickwatch_t *qw, uint8_t slot, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode)
{
	if (qw == NULL || slot >= QUICKWATCH_MAX || rx_hz == 0) {
		return -1;
	}
	int dup = quickwatch_find_vfo(qw, rx_hz);
	if (dup >= 0 && (uint8_t)dup != slot) {
		return -1;
	}
	bool was = qw->pin[slot].kind != QUICKWATCH_EMPTY;
	qw->pin[slot] = (quickwatch_pin_t){
		.kind = QUICKWATCH_VFO,
		.pos = (uint16_t)(vfo_idx & 1u),
		.rx_hz = rx_hz,
		.mode = mode,
	};
	if (!was) {
		clear_sig(&qw->sig[slot]);
	}
	recount(qw);
	return (int)slot;
}

int quickwatch_pin_channel(quickwatch_t *qw, uint16_t zone, uint16_t pos, uint16_t number)
{
	if (number == 0 || quickwatch_find_channel(qw, number) >= 0) {
		return -1;
	}
	int slot = quickwatch_lowest_free(qw);
	if (slot < 0) {
		return -1;
	}
	return quickwatch_set_channel(qw, (uint8_t)slot, zone, pos, number);
}

int quickwatch_pin_vfo(quickwatch_t *qw, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode)
{
	if (rx_hz == 0 || quickwatch_find_vfo(qw, rx_hz) >= 0) {
		return -1;
	}
	int slot = quickwatch_lowest_free(qw);
	if (slot < 0) {
		return -1;
	}
	return quickwatch_set_vfo(qw, (uint8_t)slot, vfo_idx, rx_hz, mode);
}

bool quickwatch_unpin_at(quickwatch_t *qw, uint8_t index)
{
	if (qw == NULL || index >= QUICKWATCH_MAX || qw->pin[index].kind == QUICKWATCH_EMPTY) {
		return false;
	}
	memset(&qw->pin[index], 0, sizeof qw->pin[index]);
	clear_sig(&qw->sig[index]);
	recount(qw);
	fix_indices_after_clear(qw, index);
	return true;
}

bool quickwatch_unpin_channel(quickwatch_t *qw, uint16_t number)
{
	int i = quickwatch_find_channel(qw, number);
	return i >= 0 && quickwatch_unpin_at(qw, (uint8_t)i);
}

bool quickwatch_unpin_vfo(quickwatch_t *qw, uint32_t rx_hz)
{
	int i = quickwatch_find_vfo(qw, rx_hz);
	return i >= 0 && quickwatch_unpin_at(qw, (uint8_t)i);
}

bool quickwatch_swap(quickwatch_t *qw, uint8_t a, uint8_t b)
{
	if (qw == NULL || a >= QUICKWATCH_MAX || b >= QUICKWATCH_MAX || a == b) {
		return false;
	}
	if (qw->pin[a].kind == QUICKWATCH_EMPTY || qw->pin[b].kind == QUICKWATCH_EMPTY) {
		return false;
	}
	quickwatch_pin_t tp = qw->pin[a];
	quickwatch_signal_t ts = qw->sig[a];
	qw->pin[a] = qw->pin[b];
	qw->sig[a] = qw->sig[b];
	qw->pin[b] = tp;
	qw->sig[b] = ts;
	// The receiver and the mini-scan stay on their channels
	uint8_t *const idx[] = { &qw->at, &qw->reply_at, &qw->skip_at };
	for (uint8_t i = 0; i < 3; i++) {
		if (*idx[i] == a || *idx[i] == b) {
			*idx[i] ^= a ^ b;
		}
	}
	return true;
}

int quickwatch_next(const quickwatch_t *qw, uint8_t from)
{
	return quickwatch_next_skip(qw, from, 0xFFu);
}

int quickwatch_next_skip(const quickwatch_t *qw, uint8_t from, uint8_t skip_at)
{
	if (qw == NULL || qw->count == 0) {
		return -1;
	}
	uint8_t i = from < QUICKWATCH_MAX ? from : 0;
	for (uint8_t n = 0; n < QUICKWATCH_MAX; n++) {
		i = (uint8_t)((i + 1u) % QUICKWATCH_MAX);
		if (i == skip_at) {
			continue;
		}
		if (qw->pin[i].kind != QUICKWATCH_EMPTY) {
			return (int)i;
		}
	}
	return -1;	// only the skipped pin exists, or none
}

static bool slot_ok(const quickwatch_t *qw, uint8_t index)
{
	return qw != NULL && index < QUICKWATCH_MAX && qw->pin[index].kind != QUICKWATCH_EMPTY;
}

void quickwatch_note_signal(quickwatch_t *qw, uint8_t index, uint8_t peak, uint32_t now_ms)
{
	if (!slot_ok(qw, index)) {
		return;
	}
	if (peak > qw->sig[index].peak) {
		qw->sig[index].peak = peak;
	}
	if (peak > qw->sig[index].live) {
		qw->sig[index].live = peak;
	} else if (peak != 0) {
		qw->sig[index].live = peak;
	}
	qw->sig[index].live_dim = 0;
	qw->sig[index].fm_open_ms = 0;
	if (now_ms != 0) {
		qw->sig[index].heard_ms = now_ms;
	}
}

void quickwatch_note_live(quickwatch_t *qw, uint8_t index, uint8_t live, uint32_t now_ms)
{
	if (!slot_ok(qw, index)) {
		return;
	}
	qw->sig[index].live = live;
	qw->sig[index].live_dim = 0;
	if (live != 0) {
		if (live > qw->sig[index].peak) {
			qw->sig[index].peak = live;
		}
		if (now_ms != 0) {
			qw->sig[index].heard_ms = now_ms;
		}
	}
}

void quickwatch_note_interference(quickwatch_t *qw, uint8_t index, uint8_t live)
{
	if (!slot_ok(qw, index)) {
		return;
	}
	qw->sig[index].live = live;
	qw->sig[index].live_dim = live != 0 ? 1u : 0u;
	// Keep fm_open_ms: a no-tone FM carrier is interference until the 1 s D7 timer, and clearing the stamp every poll would restart it
}

void quickwatch_clear_live(quickwatch_t *qw, uint8_t index)
{
	if (!slot_ok(qw, index)) {
		return;
	}
	qw->sig[index].live = 0;
	qw->sig[index].live_dim = 0;
	qw->sig[index].fm_open_ms = 0;
}

void quickwatch_note_quiet(quickwatch_t *qw, uint8_t index, uint8_t reading)
{
	if (!slot_ok(qw, index)) {
		return;
	}
	// Slow average of quiet readings; clamp so a steady carrier cannot raise the floor forever
	uint8_t floor = qw->sig[index].floor;
	if (floor == 0) {
		qw->sig[index].floor = reading != 0 ? reading : 1u;
		return;
	}
	uint16_t next = ((uint16_t)floor * 7u + (uint16_t)reading) / 8u;
	if (next > 40u) {
		next = 40u;	// upper limit (ADR D7)
	}
	if (next == 0) {
		next = 1;
	}
	qw->sig[index].floor = (uint8_t)next;
}

uint8_t quickwatch_bar_steps(uint8_t reading)
{
	return quickwatch_bar_steps_floor(reading, 0);
}

uint8_t quickwatch_bar_steps_floor(uint8_t reading, uint8_t floor)
{
	if (reading == 0) {
		return 0;
	}
	// Floor is the bar's zero: only the strength above it fills steps
	uint8_t above = reading;
	if (floor != 0 && reading > floor) {
		above = (uint8_t)(reading - floor);
	} else if (floor != 0 && reading <= floor) {
		return 0;
	}
	uint16_t span = floor != 0 && floor < 80u ? (uint16_t)(80u - floor) : 80u;
	if (span == 0) {
		span = 1;
	}
	// 1..80 → 1..12
	uint16_t s = ((uint16_t)above * QUICKWATCH_BAR_STEPS + (span - 1u)) / span;
	if (s == 0) {
		s = 1;
	}
	if (s > QUICKWATCH_BAR_STEPS) {
		s = QUICKWATCH_BAR_STEPS;
	}
	return (uint8_t)s;
}

uint8_t quickwatch_fade_age(const quickwatch_signal_t *sig, uint32_t now_ms)
{
	if (sig == NULL || sig->peak == 0 || sig->heard_ms == 0 || now_ms == 0) {
		return QW_FADE_NONE;
	}
	uint32_t age = now_ms - sig->heard_ms;
	if (age < QUICKWATCH_FADE_RECENT_MS) {
		return QW_FADE_RECENT;
	}
	if (age < QUICKWATCH_FADE_OLDER_MS) {
		return QW_FADE_OLDER;
	}
	return QW_FADE_NONE;
}

static void pack_slot(const quickwatch_pin_t *p, uint8_t *s)
{
	memset(s, 0, QUICKWATCH_REC_SLOT);
	s[0] = p->kind;
	if (p->kind == QUICKWATCH_CHANNEL) {
		s[1] = (uint8_t)p->number;
		s[2] = (uint8_t)(p->number >> 8);
		s[3] = (uint8_t)p->zone;
		s[4] = (uint8_t)(p->zone >> 8);
		s[5] = (uint8_t)p->pos;
		s[6] = (uint8_t)(p->pos >> 8);
	} else if (p->kind == QUICKWATCH_VFO) {
		s[1] = (uint8_t)(p->pos & 1u);
		s[2] = p->mode;
		s[3] = (uint8_t)p->rx_hz;
		s[4] = (uint8_t)(p->rx_hz >> 8);
		s[5] = (uint8_t)(p->rx_hz >> 16);
		s[6] = (uint8_t)(p->rx_hz >> 24);
	}
}

uint16_t quickwatch_pack(const quickwatch_t *qw, uint8_t *out, uint16_t cap)
{
	if (out == NULL || cap < QUICKWATCH_REC_LEN) {
		return 0;
	}
	memset(out, 0, QUICKWATCH_REC_LEN);
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		pack_slot(&qw->pin[i], out + (size_t)i * QUICKWATCH_REC_SLOT);
	}
	return QUICKWATCH_REC_LEN;
}

void quickwatch_unpack(quickwatch_t *qw, const uint8_t *in, uint16_t len)
{
	quickwatch_clear(qw);
	if (in == NULL || len < QUICKWATCH_REC_SLOT) {
		return;
	}
	uint8_t slots = (uint8_t)(len / QUICKWATCH_REC_SLOT);
	if (slots > QUICKWATCH_MAX) {
		slots = QUICKWATCH_MAX;
	}
	for (uint8_t i = 0; i < slots; i++) {
		const uint8_t *s = in + (size_t)i * QUICKWATCH_REC_SLOT;
		uint8_t kind = s[0];
		if (kind == QUICKWATCH_CHANNEL) {
			uint16_t number = (uint16_t)s[1] | ((uint16_t)s[2] << 8);
			uint16_t zone = (uint16_t)s[3] | ((uint16_t)s[4] << 8);
			uint16_t pos = (uint16_t)s[5] | ((uint16_t)s[6] << 8);
			(void)quickwatch_set_channel(qw, i, zone, pos, number);
		} else if (kind == QUICKWATCH_VFO) {
			uint32_t hz = (uint32_t)s[3] | ((uint32_t)s[4] << 8) | ((uint32_t)s[5] << 16) |
				      ((uint32_t)s[6] << 24);
			(void)quickwatch_set_vfo(qw, i, s[1] & 1u, hz, s[2]);
		}
	}
}

#endif // CONFIG_QUICK_WATCH
