// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of a zone scan's last heard list (radio_view_t.scan_heard): one entry per channel, newest first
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
#endif
#endif
