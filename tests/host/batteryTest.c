// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The battery average and charge estimate (drivers/power/battery) and session voltage history (core/radio/battery.c):
// fixed-size RAM history, rescaling that preserves the starting sample across long runs, gap handling, and reset
#include <stdio.h>
#include "power/battery/battery.h"
#include "radio/battery.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static uint32_t reading = 8000, reads;

static uint32_t read_mv(void)
{
	reads++;
	return reading;
}

int main(void)
{
	battery_avg_t a = { 0 };
	CHECK(battery_avg_mv(&a, 0, read_mv) == 8000 && reads == 1);
	reading = 7200;
	CHECK(battery_avg_mv(&a, BATTERY_AVG_MS - 1, read_mv) == 8000 && reads == 1);	// too soon: no new reading
	CHECK(battery_avg_mv(&a, BATTERY_AVG_MS, read_mv) == 7900 && reads == 2);	// 8000 - 800 / 8
	uint32_t t = BATTERY_AVG_MS;
	for (int i = 0; i < 60; i++) {
		t += BATTERY_AVG_MS;
		battery_avg_mv(&a, t, read_mv);
	}
	CHECK(battery_avg_mv(&a, t, read_mv) >= 7200 && battery_avg_mv(&a, t, read_mv) <= 7208);
	// the millisecond counter wraps between two readings
	battery_avg_t w = { 0 };
	reading = 7000;
	battery_avg_mv(&w, 0xFFFFFF00u, read_mv);
	reading = 7800;
	CHECK(battery_avg_mv(&w, 0xFFFFFF00u + BATTERY_AVG_MS, read_mv) == 7100);

	CHECK(battery_linear_pct(6000, 6400, 8200) == 0 && battery_linear_pct(6400, 6400, 8200) == 0);
	CHECK(battery_linear_pct(7300, 6400, 8200) == 50 && battery_linear_pct(8200, 6400, 8200) == 100);
	CHECK(battery_linear_pct(9000, 6400, 8200) == 100);

	// Session battery voltage history (u241): fixed RAM, rescaling keeps the first sample, clears on restart
	CHECK(sizeof(batt_hist_t) <= 128u);
	batt_t b;
	batt_init(&b);
	CHECK(b.hist.count == 0u && b.hist.start_mv == 0u && b.hist.current_mv == 0u);
	// Invalid zero readings are ignored
	batt_update(&b, 0, 6400, 6000, 1000u);
	CHECK(b.hist.count == 0u && b.hist.start_mv == 0u);

	// Short session (10 s at 1 s cadence): no rescale yet, exact bucket values
	for (uint32_t s = 0; s < 10u; s++) {
		batt_update(&b, (uint16_t)(8300u - s * 10u), 6400, 6000, 1000u + s * 1000u);
	}
	CHECK(b.hist.count == 10u && b.hist.bucket_ms == BATT_HIST_BASE_MS);
	CHECK(b.hist.start_mv == 8300u && b.hist.mv[0] == 8300u);
	CHECK(b.hist.current_mv == 8210u && b.hist.mv[9] == 8210u);
	CHECK(b.hist.last_ms - b.hist.start_ms == 9000u);

	// Fill up to BATT_HIST_MAX (48 s): still no rescale
	for (uint32_t s = 10u; s < BATT_HIST_MAX; s++) {
		batt_update(&b, (uint16_t)(8300u - s * 5u), 6400, 6000, 1000u + s * 1000u);
	}
	CHECK(b.hist.count == BATT_HIST_MAX && b.hist.bucket_ms == BATT_HIST_BASE_MS);
	CHECK(b.hist.mv[0] == 8300u);

	// Next sample (49th second) triggers 2x rescale while keeping mv[0] == start_mv
	batt_update(&b, 8000u, 6400, 6000, 1000u + BATT_HIST_MAX * 1000u);
	CHECK(b.hist.bucket_ms == BATT_HIST_BASE_MS * 2u);
	CHECK(b.hist.count == BATT_HIST_MAX / 2u + 1u);
	CHECK(b.hist.start_mv == 8300u && b.hist.mv[0] == 8300u);
	CHECK(b.hist.current_mv == 8000u && b.hist.mv[BATT_HIST_MAX / 2u] == 8000u);

	// Extended 12-hour session (43,200 s at 1 s cadence): fixed RAM, start_mv stays pinned at bucket 0
	batt_init(&b);
	for (uint32_t s = 0; s <= 43200u; s++) {
		uint16_t mv = (uint16_t)(8360u - (s * 1500u) / 43200u);	// steady discharge 8.36 V -> 6.86 V
		batt_update(&b, mv, 6400, 6000, 5000u + s * 1000u);
	}
	CHECK(b.hist.start_mv == 8360u && b.hist.mv[0] == 8360u);
	CHECK(b.hist.current_mv == 6860u);
	CHECK(b.hist.last_ms - b.hist.start_ms == 43200000u);
	CHECK(b.hist.count >= BATT_HIST_MAX / 2u && b.hist.count <= BATT_HIST_MAX);
	CHECK(b.hist.bucket_ms == BATT_HIST_BASE_MS * 1024u);
	// Monotonic discharge trend across non-empty buckets
	uint16_t prev = b.hist.mv[0];
	for (uint8_t i = 1; i < b.hist.count; i++) {
		CHECK(b.hist.mv[i] != 0u && b.hist.mv[i] <= prev);
		prev = b.hist.mv[i];
	}

	// Unsampled gap (e.g. long TX) leaves gap buckets zero and preserves start_mv across multi-fold jump
	batt_init(&b);
	batt_hist_record(&b.hist, 8200u, 1000u);
	batt_hist_record(&b.hist, 8180u, 2000u);
	batt_hist_record(&b.hist, 7900u, 1000u + 120000u);	// 120 s jump triggers folds
	CHECK(b.hist.start_mv == 8200u && b.hist.mv[0] == 8200u);
	CHECK(b.hist.current_mv == 7900u && b.hist.count <= BATT_HIST_MAX);
	CHECK(b.hist.mv[b.hist.count - 1u] == 7900u);
	CHECK(b.hist.mv[b.hist.count / 2u] == 0u);		// middle of the unsampled gap stays 0

	// Snapshot matches recorded state and restart (batt_init) clears everything in RAM
	batt_hist_view_t snap;
	batt_hist_snapshot(&b.hist, &snap);
	CHECK(snap.count == b.hist.count && snap.start_mv == 8200u && snap.current_mv == 7900u &&
	      snap.mv[0] == 8200u && snap.last_ms - snap.start_ms == 120000u);
	batt_init(&b);
	CHECK(b.hist.count == 0u && b.hist.start_mv == 0u && b.hist.current_mv == 0u && b.hist.mv[0] == 0u);

	if (failures) {
		printf("batteryTest: %d failures\n", failures);
		return 1;
	}
	printf("batteryTest: all passed\n");
	return 0;
}
