// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The core view's test TX limit lines of a dedicated test image (CONFIG_TX_LIMIT_TEST; radio-features.md 3.1.1)
#include "debuglink.h"
#include "radio/tx_limit.h"
#include "dl_fmt.h"
#if CONFIG_DEBUGLINK && CONFIG_TX_LIMIT_TEST

// One line holds the whole list: dl_text keeps a line whole or drops it, so a reader never sees half a list. A list of
// TX_LIMIT_MAX frequencies of 10 digits, the commas and the newline fit this buffer with room to spare
#define HZ_LINE_MAX (sizeof("txlim.hz=\n") + TX_LIMIT_MAX * sizeof("4294967295"))

void debuglink_view_txlim(dl_text_t *t)
{
	tx_limit_info_t l;
	uint32_t hz[TX_LIMIT_MAX];
	char line[HZ_LINE_MAX];
	size_t len = 0;

	tx_limit_get(&l, hz, TX_LIMIT_MAX);
	dl_text(t, "txlim=%s\ntxlim.n=%u\n", l.block ? "block" : l.n != 0 ? "list" : "off", l.n);
	len += dl_fmt(line + len, sizeof(line) - len, "txlim.hz=");
	for (uint8_t i = 0; i < l.n && i < TX_LIMIT_MAX; i++) {
		len += dl_fmt(line + len, sizeof(line) - len, i ? ",%u" : "%u", (unsigned)hz[i]);
	}
	dl_fmt(line + len, sizeof(line) - len, "\n");
	// The mark says this image starts blocked and lists the limit; it is before the counters, so a reply that outgrows
	// its frame loses the counters first
	dl_text(t, "txlim.test=1\n%s", line);
	dl_text(t, "txlim.refused=%u\ntxlim.last_hz=%u\n", (unsigned)l.refused, (unsigned)l.last_hz);
}
#endif
