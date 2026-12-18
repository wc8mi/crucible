// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The last heard store's order and helpers (radio_view_t.scan_heard): one entry per channel, newest first. A zone scan and Quick Watch write it
#ifndef RADIO_SCAN_HEARD_H
#define RADIO_SCAN_HEARD_H
#include <string.h>
#include "radio/radio.h"

#if CONFIG_SCAN
// Bring channel `number` (not 0) to the front. A channel not listed takes an empty entry there, with number 0, and
// the oldest drops off a full list. True when the order changed
static inline bool scan_heard_front(radio_scan_heard_t list[RADIO_SCAN_HEARD_MAX], uint16_t number)
{
	if (list[0].number == number)
		return false;
	unsigned i = 1;
	while (i < RADIO_SCAN_HEARD_MAX - 1 && list[i].number != number && list[i].number != 0)
		i++;
	radio_scan_heard_t e = list[i];
	if (e.number != number)
		memset(&e, 0, sizeof e);
	memmove(&list[1], &list[0], i * sizeof list[0]);
	list[0] = e;
	return true;
}

// What one decode of a channel says. caller may be NULL or "": no talker known yet
typedef struct {
	uint16_t number, pos;	// channel record and position in the scan's zone
	uint16_t zone;		// zone index at the note (0 on a single-zone zone scan is fine)
	uint8_t mode;
	uint32_t caller_id, tg;
	uint32_t noted_ms;	// wall clock when noted (age); 0 leaves the previous stamp
	const char *caller;
} scan_heard_obs_t;

// Record a decode in the store: the channel to the front, its latest talker kept. `continuing` is the same
// transmission as the last note of this channel (the talker may only fill in); false starts a new one and clears the
// talker. Whoever scans (a zone scan, Quick Watch) calls this on a decode, whatever Scan display is set to: that
// setting only decides whether a zone scan draws the list. True when the entries changed, so the caller republishes
static inline bool scan_heard_note(radio_scan_heard_t list[RADIO_SCAN_HEARD_MAX], const scan_heard_obs_t *o,
				   bool continuing)
{
	if (o->number == 0)
		return false;
	const char *caller = o->caller ? o->caller : "";
	bool changed = scan_heard_front(list, o->number);
	radio_scan_heard_t *h = &list[0];
	if (!continuing || h->number != o->number) {
		// A new transmission: the channel's last talker is no longer the latest
		memset(h, 0, sizeof *h);
		h->number = o->number;
		h->mode = o->mode;
		changed = true;
	}
	h->pos = o->pos;
	h->zone = o->zone;
	if ((o->caller_id != 0 || *caller != '\0') &&
	    (o->caller_id != h->caller_id || o->tg != h->tg || strcmp(caller, h->caller) != 0)) {
		h->caller_id = o->caller_id;
		h->tg = o->tg;
		strncpy(h->caller, caller, sizeof h->caller - 1);
		changed = true;
	}
	// Stamp age only when the entry moved or its talker changed (not every poll of the same hold)
	if (changed && o->noted_ms != 0)
		h->noted_ms = o->noted_ms;
	return changed;
}

// The entries in use: they are the first ones, up to the first empty
static inline unsigned scan_heard_count(const radio_scan_heard_t list[RADIO_SCAN_HEARD_MAX])
{
	unsigned n = 0;
	while (n < RADIO_SCAN_HEARD_MAX && list[n].number != 0)
		n++;
	return n;
}
#endif
#endif
