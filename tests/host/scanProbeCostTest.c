// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the FM tone probe costs a scan stop, observed per stop: a persistent carrier that never matches its tone, over
// four stops in a row, with the probe at 350 ms (the default) and 800 ms (RadioFoundry #2113's value). A stop
// is timed from its retune to the poll that moves on, polled every 25 ms as the radio core does. scan_t.times[] (the
// debug link's scan.t_same and scan.t_change) counts only stops left from LISTEN with nothing heard, so it never
// sees these stops: the observation here is the only per-stop figure. Quick Watch builds its scan_cfg_t with the same
// probe (scan_config, SCAN_QUICK), so the stop times hold there too. The decision is in docs/crucible/dcs-probe-u254.md
#include <stdio.h>
#include <stdbool.h>
#include <string.h>
#include "radio/scan.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define POLL_MS 25u
#define STOPS 4u

typedef struct {
	uint32_t ms[STOPS];
	uint32_t timed;		// stops scan_t.times[] counted (both kinds)
} run_t;

// Four stops with a constant signal. carrier: a carrier that never matches its tone. quiet_polls: the early exit
static run_t run_stops(uint16_t dwell, uint16_t probe, bool carrier, uint8_t quiet_polls)
{
	scan_t s;
	memset(&s, 0, sizeof s);
	scan_cfg_t cfg = { .settle_ms = 50, .dwell_ms = dwell, .probe_ms = probe, .quiet_polls = quiet_polls,
			   .resume = SCAN_RESUME_CARRIER };
	run_t r = { { 0 }, 0 };
	scan_begin(&s, SCAN_ZONE, &cfg, 0);
	uint32_t tuned = 0, now = 0;
	scan_tuned(&s, now);
	scan_timed(&s, SCAN_T_SAME, 1000);
	for (unsigned k = 0; k < STOPS; k++) {
		for (;;) {
			now += POLL_MS;
			scan_quiet(&s, now, !carrier);
			if (scan_poll(&s, now, false, carrier, false) == SCAN_ACT_NEXT) {
				break;
			}
			if (now - tuned > 5000) {
				return r;
			}
		}
		r.ms[k] = now - tuned;
		tuned = now;
		scan_tuned(&s, now);
		scan_timed(&s, SCAN_T_SAME, 1000);
	}
	r.timed = s.times[SCAN_T_SAME].n + s.times[SCAN_T_CHANGE].n;
	return r;
}

static bool all_stops(const run_t *r, uint32_t ms)
{
	for (unsigned k = 0; k < STOPS; k++) {
		if (r->ms[k] != ms) {
			return false;
		}
	}
	return true;
}

int main(void)
{
	// DCS RX tone: dwell 150 + probe (no CTCSS minimum applies). 500 ms from the retune now, 950 ms at 800
	run_t dcs350 = run_stops(150, 350, true, 0), dcs800 = run_stops(150, 800, true, 0);
	CHECK(all_stops(&dcs350, 500) && all_stops(&dcs800, 950));
	// CTCSS RX tone: scan_config raises the probe so dwell + probe reaches RADIO_SCAN_CTCSS_MIN_MS (700): 550 ms
	// here. 700 ms from the retune now, 950 ms at 800
	run_t ct350 = run_stops(150, 700 - 150, true, 0), ct800 = run_stops(150, 800, true, 0);
	CHECK(all_stops(&ct350, 700) && all_stops(&ct800, 950));
	// The probe stops are not in scan.t_same / scan.t_change
	CHECK(dcs350.timed == 0 && dcs800.timed == 0 && ct350.timed == 0 && ct800.timed == 0);
	// Empty stops leave early (two quiet polls past the settle) whatever the probe is, and are in t_same
	run_t e350 = run_stops(150, 350, false, 2), e800 = run_stops(150, 800, false, 2);
	CHECK(all_stops(&e350, 75) && all_stops(&e800, 75));
	CHECK(e350.timed == STOPS && e800.timed == STOPS);
	// ... and keep the dwell without the early exit; toneless FM (probe 0) with a carrier leaves at the dwell too
	run_t d350 = run_stops(150, 350, false, 0), d800 = run_stops(150, 800, false, 0), tl = run_stops(150, 0, true, 0);
	CHECK(all_stops(&d350, 150) && all_stops(&d800, 150) && all_stops(&tl, 150));
	printf("unmatched carrier, ms per stop: DCS %u -> %u, CTCSS %u -> %u; empty stop %u (early exit), %u (dwell)\n",
	       dcs350.ms[0], dcs800.ms[0], ct350.ms[0], ct800.ms[0], e800.ms[0], d800.ms[0]);
	if (failures == 0) {
		printf("scan probe cost: all checks passed\n");
	}
	return failures != 0;
}
