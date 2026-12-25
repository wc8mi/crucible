// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "radio/last_heard.h"

#include <string.h>

#include "config.h"
#include "radio/radio.h"

#if CONFIG_LAST_HEARD

// The same FM channel, or a call to the same target. loose: a DMR slot that one of them doesn't know (0) is no difference
static __attribute__((noinline)) bool same_target(const last_heard_t *a, const last_heard_t *b, bool loose)
{
	uint8_t differ = a->flags ^ b->flags;
	if (a->mode != b->mode || (differ & LAST_HEARD_PRIVATE) != 0) {
		return false;
	}
	if (a->mode == RADIO_MODE_FM) {
		if ((differ & (LAST_HEARD_VFO | LAST_HEARD_VFO_B)) != 0) {
			return false;
		}
		return (a->flags & LAST_HEARD_VFO) != 0 ? a->rx_hz == b->rx_hz : a->number == b->number;
	}
	if (a->mode == RADIO_MODE_DMR && a->ts != b->ts && !(loose && (a->ts == 0 || b->ts == 0))) {
		return false;
	}
	if (a->mode == RADIO_MODE_YSF && a->code != b->code) {
		return false;
	}
	return a->dst == b->dst && strcmp(a->to, b->to) == 0;
}

// Of two entries of one mode. With an ID the text is only the alias; FM has neither
static __attribute__((noinline)) bool same_caller(const last_heard_t *a, const last_heard_t *b)
{
	return a->id == b->id && (a->id != 0 || strcmp(a->call, b->call) == 0);
}

static bool same_call(const last_heard_t *a, const last_heard_t *b, bool loose)
{
	return same_target(a, b, loose) && same_caller(a, b);
}

bool last_heard_answers(const last_heard_t *e, const last_heard_t *o)
{
	if (e->mode != RADIO_MODE_FM && e->mode == o->mode && same_caller(e, o)) {
		return true;
	}
	return (e->flags & LAST_HEARD_PRIVATE) == 0 && same_target(e, o, true);
}

bool last_heard_same(const last_heard_t *a, const last_heard_t *b)
{
	return same_call(a, b, false);
}

bool last_heard_continues(const last_heard_t *e, last_heard_t *o)
{
	if (e->rx_hz != o->rx_hz || !same_call(e, o, true)) {
		return false;
	}
	if (o->mode == RADIO_MODE_DMR) {
		if (o->ts == 0) {
			o->ts = e->ts;
		}
		if (o->code == LAST_HEARD_NO_CODE) {
			o->code = e->code;
		}
	}
	return true;
}

// The entry of the same key as o, from the place i on, or -1
static __attribute__((noinline)) int key_place(const last_heard_t list[LAST_HEARD_MAX], unsigned i, const last_heard_t *o)
{
	for (; i < LAST_HEARD_MAX; i++) {
		if (list[i].serial != 0 && same_call(&list[i], o, false)) {
			return (int)i;
		}
	}
	return -1;
}

uint32_t last_heard_note(last_heard_t list[LAST_HEARD_MAX], last_heard_t *o, bool continuing, uint32_t now_ms,
			 uint32_t *next_serial, bool *changed)
{
	o->flags |= LAST_HEARD_LIVE;
	o->at_ms = now_ms;
	bool slot = false;
	if (continuing) {
		o->at_ms = list[0].at_ms;
		o->flags |= list[0].flags & LAST_HEARD_PLAYED;
		slot = o->mode == RADIO_MODE_DMR && list[0].ts != o->ts;
	}
	int at = key_place(list, slot, o);
	if (slot) {
		// The call in list[0] has its slot now. An older entry that turns out to be the same call takes its place
		if (at > 0) {
			memmove(&list[0], &list[1], (LAST_HEARD_MAX - 1u) * sizeof list[0]);
			memset(&list[LAST_HEARD_MAX - 1u], 0, sizeof list[0]);
			at--;
		} else {
			at = 0;
		}
	}
	unsigned i = LAST_HEARD_MAX - 1u;	// a new entry in a full list drops the oldest
	if (at >= 0) {
		i = (unsigned)at;
		o->serial = list[i].serial;
		if (o->call[0] == '\0') {
			strcpy(o->call, list[i].call);	// the alias comes a while into the call
		}
	} else {
		if (++*next_serial == 0) {
			*next_serial = 1;
		}
		o->serial = *next_serial;
	}
	*changed = slot || i != 0 || memcmp(&list[0], o, sizeof *o) != 0;
	if (*changed) {
		memmove(&list[1], &list[0], i * sizeof list[0]);
		list[0] = *o;
	}
	return o->serial;
}

int last_heard_find(const last_heard_t list[LAST_HEARD_MAX], uint32_t serial)
{
	for (unsigned i = 0; serial != 0 && i < LAST_HEARD_MAX; i++) {
		if (list[i].serial == serial) {
			return (int)i;
		}
	}
	return -1;
}

bool last_heard_end(last_heard_t list[LAST_HEARD_MAX], uint32_t serial, uint32_t now_ms)
{
	int i = last_heard_find(list, serial);
	if (i < 0 || (list[i].flags & LAST_HEARD_LIVE) == 0) {
		return false;
	}
	list[i].flags &= (uint8_t)~LAST_HEARD_LIVE;
	list[i].at_ms = now_ms;
	return true;
}

unsigned last_heard_count(const last_heard_t list[LAST_HEARD_MAX])
{
	unsigned n = 0;
	while (n < LAST_HEARD_MAX && list[n].serial != 0) {
		n++;
	}
	return n;
}

bool last_heard_clamp(last_heard_t list[LAST_HEARD_MAX], uint32_t now_ms)
{
	bool held = false;
	for (unsigned i = 0; i < LAST_HEARD_MAX; i++) {
		if (list[i].serial != 0 && now_ms - list[i].at_ms > LAST_HEARD_AGE_MAX_MS) {
			list[i].at_ms = now_ms - LAST_HEARD_AGE_MAX_MS;
			held = true;
		}
	}
	return held;
}

uint32_t last_heard_age(const last_heard_t *e, uint32_t now_ms)
{
	return (e->flags & LAST_HEARD_LIVE) != 0 ? 0u : now_ms - e->at_ms;
}
#endif
