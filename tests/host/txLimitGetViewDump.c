// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The firmware's own GET_VIEW reply for the core section, as bytes, for the host tools' tests (tests/hil): the real
// core_section() (debuglink_view.c, cut out of that file by the Makefile, so no copy of it is kept here), the real
// test TX limit and the bounded reply rule cmd_get_view uses (dl_text_view_open and _close, dl_fmt.h).
//
//   txLimitGetViewDump <state> <block 0|1> [hz ...]     the reply payload as hex: status, ms, next section, text
//
// state: the radio's state (0 idle, 1 rx, 2 tx, 3 tx_denied, 9 one the view has no name for). The limit is set as the
// debug link's RADIO op 35 does (tx_limit_set), so the reply carries exactly what an image of this build would say:
// built with CONFIG_TX_LIMIT_TEST=1 it is a dedicated test image's, with 0 an ordinary one's. The view's tail (the
// stubs below give an idle FM channel with every optional section of a large build) outgrows the reply, as on a
// radio, so the reply ends with truncated=1.
//
// DUMP_MODE (radio_mode_t: 0 FM, 1 DMR, 2 P25) and DUMP_HOTSPOT (1: the hotspot has the radio) set what the view shows;
// unset, an FM channel with no hotspot.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "debuglink/dl_frame.h"
#include "dlCoreView.h"

const board_t board = { .power_count = 2, .power_names = (const char *[]){"1 W", "5 W"} };
uint16_t codeplug_zone_count(void) { return 15; }
uint32_t codeplug_channel_errors(void) { return 0; }
uint32_t radio_view_serial(void) { return 104; }
bool radio_view_wakes(const radio_view_t *v) { (void)v; return false; }
void radio_req_stats(uint32_t *handled, uint32_t *dropped) { *handled = 104; *dropped = 0; }
bool radio_get_satellite_view(radio_satellite_view_t *out)
{
	*out = (radio_satellite_view_t){0};
	return false;
}
bool clock_now(int64_t *utc, uint8_t *source, uint32_t now)
{
	(void)now;
	*utc = 1798000000;
	*source = 2;
	return true;
}
uint32_t clock_age_s(uint32_t now) { (void)now; return 1; }
uint32_t hal_millis(void) { return 60000; }

int main(int argc, char **argv)
{
	if (argc < 3) {
		fprintf(stderr, "usage: %s state block [hz ...]\n", argv[0]);
		return 2;
	}
	uint32_t hz[TX_LIMIT_MAX];
	unsigned n = 0;
	for (int i = 3; i < argc && n < TX_LIMIT_MAX; i++) {
		hz[n++] = (uint32_t)strtoul(argv[i], NULL, 10);
	}
	if (!tx_limit_set(atoi(argv[2]) != 0, hz, (uint8_t)n)) {
		return 2;
	}
	static radio_view_t view;
	strcpy(view.zone_name, "Local channels");
	strcpy(view.ch.name, "Repeater");
	view.ch.rx_hz = view.ch.tx_hz = 438000000;
	view.zone_size = 20;
	view.channel_number = 503;
	view.rssi_dbm = -115;
	view.state = (uint8_t)atoi(argv[1]);
	const char *mode = getenv("DUMP_MODE"), *hotspot = getenv("DUMP_HOTSPOT");
	view.ch.mode = (radio_mode_t)(mode != NULL ? atoi(mode) : 0);
	view.hotspot = hotspot != NULL && atoi(hotspot) != 0;

	// The reply as cmd_get_view builds it: DL_REPLY_MAX bytes of payload, status, uptime and next section first
	uint8_t out[DL_REPLY_MAX];
	size_t cap = sizeof out;
	dl_text_t t;
	out[0] = 0;
	out[1] = (uint8_t)(hal_millis() & 0xFF);
	out[2] = (uint8_t)((hal_millis() >> 8) & 0xFF);
	out[3] = (uint8_t)((hal_millis() >> 16) & 0xFF);
	out[4] = 0;
	out[5] = 1;
	dl_text_view_open(&t, (char *)out + 6, cap - 6);
	core_section(&view, &t);
	dl_text_view_close(&t);
	for (size_t i = 0; i < 6 + t.len; i++) {
		printf("%02x", out[i]);
	}
	printf("\n");
	return 0;
}
