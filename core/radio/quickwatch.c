// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch pin list (quickwatch.h). Stage 1 pin/unpin plus Stage 2 bar/fade helpers.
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

int quickwatch_find_channel(const quickwatch_t *qw, uint16_t number)
{
	if (number == 0) {
		return -1;
	}
	for (uint8_t i = 0; i < qw->count; i++) {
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
	for (uint8_t i = 0; i < qw->count; i++) {
		if (qw->pin[i].kind == QUICKWATCH_VFO && qw->pin[i].rx_hz == rx_hz) {
			return (int)i;
		}
	}
	return -1;
}

static void clear_sig(quickwatch_signal_t *s)
{
	s->peak = 0;
	s->live = 0;
	s->heard_ms = 0;
}

static void compact(quickwatch_t *qw)
{
	uint8_t n = 0;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw->pin[i].kind == QUICKWATCH_EMPTY) {
			continue;
		}
		if (n != i) {
			qw->pin[n] = qw->pin[i];
			qw->sig[n] = qw->sig[i];
			qw->pin[i].kind = QUICKWATCH_EMPTY;
			clear_sig(&qw->sig[i]);
		}
		n++;
	}
	for (uint8_t i = n; i < QUICKWATCH_MAX; i++) {
		clear_sig(&qw->sig[i]);
	}
	qw->count = n;
	if (qw->at >= n) {
		qw->at = 0;
	}
	if (qw->reply_at >= n) {
		qw->reply_at = 0;
	}
	if (qw->ptt_at >= n) {
		qw->ptt_at = 0;
	}
	if (qw->skip_at >= n) {
		qw->skip_at = 0;
	}
}

int quickwatch_pin_channel(quickwatch_t *qw, uint16_t zone, uint16_t pos, uint16_t number)
{
	if (number == 0 || quickwatch_find_channel(qw, number) >= 0) {
		return -1;
	}
	if (qw->count >= QUICKWATCH_MAX) {
		return -1;
	}
	uint8_t i = qw->count;
	qw->pin[i] = (quickwatch_pin_t){
		.kind = QUICKWATCH_CHANNEL,
		.zone = zone,
		.pos = pos,
		.number = number,
	};
	clear_sig(&qw->sig[i]);
	qw->count++;
	return (int)i;
}

int quickwatch_pin_vfo(quickwatch_t *qw, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode)
{
	if (rx_hz == 0 || quickwatch_find_vfo(qw, rx_hz) >= 0) {
		return -1;
	}
	if (qw->count >= QUICKWATCH_MAX) {
		return -1;
	}
	uint8_t i = qw->count;
	qw->pin[i] = (quickwatch_pin_t){
		.kind = QUICKWATCH_VFO,
		.pos = (uint16_t)(vfo_idx & 1u),
		.rx_hz = rx_hz,
		.mode = mode,
	};
	clear_sig(&qw->sig[i]);
	qw->count++;
	return (int)i;
}

bool quickwatch_unpin_at(quickwatch_t *qw, uint8_t index)
{
	if (index >= qw->count || qw->pin[index].kind == QUICKWATCH_EMPTY) {
		return false;
	}
	qw->pin[index].kind = QUICKWATCH_EMPTY;
	compact(qw);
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

int quickwatch_next(const quickwatch_t *qw, uint8_t from)
{
	return quickwatch_next_skip(qw, from, 0xFFu);
}

int quickwatch_next_skip(const quickwatch_t *qw, uint8_t from, uint8_t skip_at)
{
	if (qw->count == 0) {
		return -1;
	}
	uint8_t i = from;
	for (uint8_t n = 0; n < qw->count; n++) {
		i = (uint8_t)((i + 1u) % qw->count);
		if (i != skip_at) {
			return (int)i;
		}
	}
	return -1;	// only the skipped pin exists
}

void quickwatch_note_signal(quickwatch_t *qw, uint8_t index, uint8_t peak, uint32_t now_ms)
{
	if (qw == NULL || index >= qw->count) {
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
	if (now_ms != 0) {
		qw->sig[index].heard_ms = now_ms;
	}
}

void quickwatch_note_live(quickwatch_t *qw, uint8_t index, uint8_t live, uint32_t now_ms)
{
	if (qw == NULL || index >= qw->count) {
		return;
	}
	qw->sig[index].live = live;
	if (live != 0) {
		if (live > qw->sig[index].peak) {
			qw->sig[index].peak = live;
		}
		if (now_ms != 0) {
			qw->sig[index].heard_ms = now_ms;
		}
	}
}

void quickwatch_clear_live(quickwatch_t *qw, uint8_t index)
{
	if (qw == NULL || index >= qw->count) {
		return;
	}
	qw->sig[index].live = 0;
}

uint8_t quickwatch_bar_steps(uint8_t reading)
{
	if (reading == 0) {
		return 0;
	}
	// 1..80 → 1..12 (style A's twelve rising steps)
	uint16_t s = ((uint16_t)reading * QUICKWATCH_BAR_STEPS + 79u) / 80u;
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

uint16_t quickwatch_pack(const quickwatch_t *qw, uint8_t *out, uint16_t cap)
{
	if (out == NULL || cap < QUICKWATCH_REC_LEN) {
		return 0;
	}
	memset(out, 0, QUICKWATCH_REC_LEN);
	for (uint8_t i = 0; i < qw->count && i < QUICKWATCH_MAX; i++) {
		const quickwatch_pin_t *p = &qw->pin[i];
		uint8_t *s = out + (size_t)i * QUICKWATCH_REC_SLOT;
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
			(void)quickwatch_pin_channel(qw, zone, pos, number);
		} else if (kind == QUICKWATCH_VFO) {
			uint32_t hz = (uint32_t)s[3] | ((uint32_t)s[4] << 8) | ((uint32_t)s[5] << 16) |
				      ((uint32_t)s[6] << 24);
			(void)quickwatch_pin_vfo(qw, s[1] & 1u, hz, s[2]);
		}
	}
}

#endif // CONFIG_QUICK_WATCH
