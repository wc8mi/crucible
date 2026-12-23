// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "radio/last_heard.h"

#include <string.h>

#include "config.h"
#include "radio/radio.h"

#if CONFIG_LAST_HEARD

bool last_heard_same(const last_heard_t *a, const last_heard_t *b)
{
	if (a->mode != b->mode) {
		return false;
	}
	uint8_t differ = a->flags ^ b->flags;
	if (a->mode == RADIO_MODE_FM) {
		if ((differ & (LAST_HEARD_VFO | LAST_HEARD_VFO_B)) != 0) {
			return false;
		}
		return (a->flags & LAST_HEARD_VFO) != 0 ? a->rx_hz == b->rx_hz : a->number == b->number;
	}
	if (a->id != b->id || a->dst != b->dst || (differ & LAST_HEARD_PRIVATE) != 0 || strcmp(a->to, b->to) != 0) {
		return false;
	}
	if (a->mode == RADIO_MODE_DMR && a->ts != b->ts) {
		return false;
	}
	if (a->mode == RADIO_MODE_YSF && a->code != b->code) {
		return false;
	}
	return a->id != 0 || strcmp(a->call, b->call) == 0;	// with an ID the text is only the alias
}

uint32_t last_heard_note(last_heard_t list[LAST_HEARD_MAX], const last_heard_t *o, bool continuing, uint32_t now_ms,
			 uint32_t *next_serial, bool *changed)
{
	unsigned i = 0;
	while (i < LAST_HEARD_MAX - 1u && list[i].serial != 0 && !last_heard_same(&list[i], o)) {
		i++;
	}
	bool known = list[i].serial != 0 && last_heard_same(&list[i], o);
	last_heard_t e = *o;
	e.flags |= LAST_HEARD_LIVE;
	e.at_ms = now_ms;
	if (known) {
		e.serial = list[i].serial;
		if (e.call[0] == '\0') {
			memcpy(e.call, list[i].call, sizeof e.call);	// the alias comes a while into the call
		}
		if (continuing) {
			e.at_ms = list[i].at_ms;
			e.flags |= list[i].flags & LAST_HEARD_PLAYED;
		}
	} else {
		if (++*next_serial == 0) {
			*next_serial = 1;
		}
		e.serial = *next_serial;
	}
	*changed = i != 0 || memcmp(&list[0], &e, sizeof e) != 0;
	if (*changed) {
		memmove(&list[1], &list[0], i * sizeof list[0]);
		list[0] = e;
	}
	return e.serial;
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
