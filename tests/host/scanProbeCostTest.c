// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the FM tone probe costs a scan stop (RadioFoundry #2113 asks for 800 ms on the MD-9600; Crucible keeps 350 ms
// until the bench measures it, docs/crucible/dcs-probe-u254.md). A stop is timed from its retune to the poll that
// moves on, polled every RADIO_POLL_MS as the radio core does. Quick Watch builds its scan_cfg_t with the same probe
// (scan_config, SCAN_QUICK), so these are its per stop costs too
#include <stdio.h>
#include <stdbool.h>
#include "radio/scan.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define POLL_MS 25u

// One stop with a constant signal: how long until the scan moves on (0 = it held instead)
static uint32_t stop_ms(uint16_t dwell, uint16_t probe, bool carrier)
{
	scan_t s = { 0 };
	scan_cfg_t cfg = { .settle_ms = 50, .dwell_ms = dwell, .probe_ms = probe, .resume = SCAN_RESUME_CARRIER };
	scan_begin(&s, SCAN_ZONE, &cfg, 0);
	scan_tuned(&s, 0);
	for (uint32_t t = POLL_MS; t < 5000; t += POLL_MS) {
		// A carrier without the tone: noise, or a signal with another tone, never an active stop
		if (scan_poll(&s, t, false, carrier, false) == SCAN_ACT_NEXT) {
			return t;
		}
	}
	return 0;
}

int main(void)
{
	// Empty channels and toneless FM (probe 0) keep the dwell, whatever the probe is
	CHECK(stop_ms(150, 350, false) == 150);
	CHECK(stop_ms(150, 800, false) == 150);
	CHECK(stop_ms(150, 0, true) == 150);
	// A carrier that doesn't match its tone holds the stop for dwell + probe
	uint32_t at350 = stop_ms(150, 350, true), at800 = stop_ms(150, 800, true);
	CHECK(at350 == 500 && at800 == 950);
	printf("carrier without the tone: %u ms a stop at 350, %u ms at 800 (+%u ms)\n", at350, at800, at800 - at350);
	if (failures == 0) {
		printf("scan probe cost: all checks passed\n");
	}
	return failures != 0;
}
