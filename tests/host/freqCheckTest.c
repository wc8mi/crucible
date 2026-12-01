// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Frequency check's estimator (core/radio/freq_check.c, docs/spec/radio-features.md 6.3) on simulated receive
// carrier samples: what it drops (transmit, stale, clipped, narrow, the same burst twice), the robust average, the
// window, the confidence, the ppm through a band's slope, the out-of-range gate and its coarse figure, and the trim
// Apply sets.
#include <stdio.h>
#include "radio/freq_check.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define UHF	440000000u
#define VHF	145000000u

// UHF 1 Hz a count, zero at 0; VHF -2 Hz a count (a high-side mixer), zero at +3 counts
static const rx_carrier_cal_t cal[2] = {
	{ .mhz_per_count = 1000, .zero_q4 = 0 },
	{ .mhz_per_count = -2000, .zero_q4 = 3 * 16 },
};
static const rx_carrier_cal_t uncal[2] = { { 0 }, { 0 } };

static uint32_t now;

// A DMR burst's PHASE_OUT extrema around mid counts, +-half counts, read age_us after the burst
static rx_carrier_sample_t burst(int mid, int half, uint32_t age_us)
{
	return (rx_carrier_sample_t){
		.source = RX_CARRIER_PHASE_EXTREMA, .low = (int16_t)(mid - half), .high = (int16_t)(mid + half),
		.age_us = age_us,
	};
}

// Offer a burst received now at hz, then move the clock on a slot pair (60 ms)
static freq_check_reject_t feed(freq_check_t *fc, rx_carrier_sample_t s, uint32_t hz, int16_t trim, bool tx)
{
	freq_check_ctx_t ctx = { .now_ms = now, .hz = hz, .trim_ppb = trim, .tx = tx };
	freq_check_reject_t r = freq_check_add(fc, &s, &ctx);
	now += 60;
	return r;
}

static void test_uncalibrated(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, uncal);
	CHECK(!freq_check_result(&fc, now, &r));
	CHECK(feed(&fc, burst(500, 2000, 1000), UHF, 0, false) == FC_OK);
	CHECK(freq_check_result(&fc, now, &r));
	CHECK(!r.calibrated && r.count == 1 && r.conf == FC_CONF_NONE);
	CHECK(r.mid_q4 == 500 * 16 && r.span_q4 == 4000 * 16);
	CHECK(r.offset_hz == 0 && r.ppb == 0);
	for (int i = 0; i < 4; i++) {
		feed(&fc, burst(500 + (i & 1), 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.conf == FC_CONF_STEADY);
	// A NULL calibration is the same as none
	freq_check_init(&fc, NULL);
	feed(&fc, burst(500, 2000, 1000), UHF, 0, false);
	CHECK(freq_check_result(&fc, now, &r) && !r.calibrated && r.mid_q4 == 500 * 16);
}

static void test_uhf_ppm(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, cal);
	// The station 500 Hz above where the radio listens: +1.14 ppm at 440 MHz
	for (int i = 0; i < 6; i++) {
		CHECK(feed(&fc, burst(500, 2000, 2000), UHF, -2100, false) == FC_OK);
	}
	CHECK(freq_check_result(&fc, now, &r));
	CHECK(r.calibrated && !r.vhf && r.hz == UHF && r.count == 6);
	CHECK(r.offset_hz == 500);
	CHECK(r.ppb == 1136);	// 500 / 440 MHz = 1136.4 ppb
	CHECK(r.conf == FC_CONF_STEADY);
	// Apply raises the band's trim by it, on the 10 ppb grid: -2100 + 1136 = -964 -> -960
	CHECK(freq_check_apply_ppb(-2100, r.ppb) == -960);

	// Below the station: negative, rounded away from zero at the half
	freq_check_reset(&fc);
	for (int i = 0; i < 6; i++) {
		feed(&fc, burst(-1000, 2000, 2000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.offset_hz == -1000 && r.ppb == -2273);
	CHECK(freq_check_apply_ppb(0, r.ppb) == -2270);
}

static void test_vhf_slope(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, cal);
	// VHF: 103 counts is 100 counts over the zero, at -2 Hz a count: the station 200 Hz below, -1.38 ppm
	for (int i = 0; i < 5; i++) {
		feed(&fc, burst(103, 1500, 1000), VHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r));
	CHECK(r.calibrated && r.vhf && r.offset_hz == -200 && r.ppb == -1379);
	// The UHF calibration alone leaves VHF uncalibrated
	const rx_carrier_cal_t uhf_only[2] = { { .mhz_per_count = 1000 }, { 0 } };
	freq_check_init(&fc, uhf_only);
	feed(&fc, burst(103, 1500, 1000), VHF, 0, false);
	CHECK(freq_check_result(&fc, now, &r) && !r.calibrated && r.vhf && r.ppb == 0);
}

static void test_rejects(void)
{
	freq_check_t fc;
	freq_check_init(&fc, cal);
	CHECK(feed(&fc, burst(0, 2000, 1000), UHF, 0, true) == FC_TX);
	CHECK(feed(&fc, burst(0, 2000, FREQ_CHECK_STALE_US + 1), UHF, 0, false) == FC_STALE);
	CHECK(feed(&fc, burst(0, 2000, FREQ_CHECK_STALE_US), UHF, 0, false) == FC_OK);
	CHECK(feed(&fc, burst(6200, 2000, 1000), UHF, 0, false) == FC_CLIPPED);	// high 8200: the 14-bit limit
	CHECK(feed(&fc, burst(-6200, 2000, 1000), UHF, 0, false) == FC_CLIPPED);
	// A source that saturates sooner (rx_carrier_sample_t.limit): the bench radio's -1213 / +1216 at every step near
	// the station's frequency, and one extreme held there while the other moved with an offset
	rx_carrier_sample_t sat = { .source = RX_CARRIER_PHASE_EXTREMA, .low = -1213, .high = 1216, .limit = 1216 };
	CHECK(feed(&fc, sat, UHF, 0, false) == FC_CLIPPED);
	sat.high = 1114;	// +250 Hz with the AFC off: low still at the limit
	CHECK(feed(&fc, sat, UHF, 0, false) == FC_CLIPPED);
	sat = (rx_carrier_sample_t){ .source = RX_CARRIER_PHASE_EXTREMA, .low = -966, .high = 1216, .limit = 1216 };
	CHECK(feed(&fc, sat, UHF, 0, false) == FC_CLIPPED);
	sat = (rx_carrier_sample_t){ .source = RX_CARRIER_PHASE_EXTREMA, .low = -900, .high = 1100, .limit = 1216,
				     .age_us = 500 };
	CHECK(feed(&fc, sat, UHF, 0, false) == FC_OK);	// both inside: a reading
	CHECK(feed(&fc, burst(0, 700, 1000), UHF, 0, false) == FC_NARROW);	// 1400 Hz: no burst's span
	CHECK(feed(&fc, burst(0, 750, 1000), UHF, 0, false) == FC_OK);
	rx_carrier_sample_t bad = burst(0, 2000, 1000);
	bad.high = bad.low;
	CHECK(feed(&fc, bad, UHF, 0, false) == FC_INVALID);
	bad = burst(0, 2000, 1000);
	bad.source = (rx_carrier_source_t)7;
	CHECK(feed(&fc, bad, UHF, 0, false) == FC_INVALID);
	CHECK(fc.rejects[FC_TX] == 1 && fc.rejects[FC_STALE] == 1 && fc.rejects[FC_CLIPPED] == 5 &&
	      fc.rejects[FC_NARROW] == 1 && fc.rejects[FC_INVALID] == 2);

	// Uncalibrated, narrow is a raw span
	freq_check_init(&fc, uncal);
	CHECK(feed(&fc, burst(0, 31, 1000), UHF, 0, false) == FC_NARROW);
	CHECK(feed(&fc, burst(0, 32, 1000), UHF, 0, false) == FC_OK);

	// The board keeps the last burst's reading: polled again 20 ms later it is older by as much, the same burst
	freq_check_init(&fc, cal);
	freq_check_ctx_t ctx = { .now_ms = now, .hz = UHF };
	rx_carrier_sample_t s = burst(0, 2000, 5000);
	CHECK(freq_check_add(&fc, &s, &ctx) == FC_OK);
	ctx.now_ms += 20;
	s.age_us += 20000;
	CHECK(freq_check_add(&fc, &s, &ctx) == FC_DUP);
	ctx.now_ms += 40;
	s.age_us = 1000;	// the next burst
	CHECK(freq_check_add(&fc, &s, &ctx) == FC_OK);
	CHECK(fc.n == 2);
	now = ctx.now_ms + 60;
}

static void test_robust(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, cal);
	// Ten bursts at +300 Hz, two caught in a fade at +2500 and -1800: the value stays on 300
	for (int i = 0; i < 10; i++) {
		feed(&fc, burst(300 + (i % 3) - 1, 2000, 1000), UHF, 0, false);
		if (i == 3) {
			feed(&fc, burst(2500, 3000, 1000), UHF, 0, false);
		}
		if (i == 7) {
			feed(&fc, burst(-1800, 3000, 1000), UHF, 0, false);
		}
	}
	CHECK(freq_check_result(&fc, now, &r));
	CHECK(r.count == 12);
	CHECK(r.offset_hz >= 299 && r.offset_hz <= 301);
	// The outliers are in the window, so not every recent sample is in the steady band
	CHECK(r.conf == FC_CONF_UNSTEADY);
	// Once they leave the 2 s steady span (and the window keeps its newest 16), it is steady again
	for (int i = 0; i < 40; i++) {
		feed(&fc, burst(300, 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.count == FREQ_CHECK_WINDOW && r.conf == FC_CONF_STEADY);
}

static void test_unsteady(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, cal);
	// +-150 Hz about +200 at 440 MHz is +-0.34 ppm: outside the +-0.1 ppm steady band
	for (int i = 0; i < 8; i++) {
		feed(&fc, burst(i & 1 ? 350 : 50, 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.conf == FC_CONF_UNSTEADY);
	CHECK(r.offset_hz == 200);
	// Within +-40 Hz (0.09 ppm): steady
	freq_check_reset(&fc);
	for (int i = 0; i < 8; i++) {
		feed(&fc, burst(i & 1 ? 240 : 160, 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.conf == FC_CONF_STEADY && r.offset_hz == 200);
	// Three recent samples are not enough
	freq_check_reset(&fc);
	for (int i = 0; i < 3; i++) {
		feed(&fc, burst(200, 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.conf == FC_CONF_UNSTEADY);
	// Samples spread more than 2 s apart: never steady however close they agree
	freq_check_reset(&fc);
	for (int i = 0; i < 6; i++) {
		feed(&fc, burst(200, 2000, 1000), UHF, 0, false);
		now += 700;
	}
	CHECK(freq_check_result(&fc, now, &r) && r.conf == FC_CONF_UNSTEADY && r.count == 6);
}

static void test_window_and_context(void)
{
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, cal);
	for (int i = 0; i < 5; i++) {
		feed(&fc, burst(100, 2000, 1000), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.count == 5);
	// The window forgets after FREQ_CHECK_WINDOW_MS
	CHECK(!freq_check_result(&fc, now + FREQ_CHECK_WINDOW_MS + 1000, &r));
	CHECK(fc.n == 0);
	now += FREQ_CHECK_WINDOW_MS + 1000;

	// A new frequency, a new trim (Apply took effect) or a new source empties it
	for (int i = 0; i < 5; i++) {
		feed(&fc, burst(100, 2000, 1000), UHF, 0, false);
	}
	feed(&fc, burst(-100, 2000, 1000), UHF + 12500u, 0, false);
	CHECK(freq_check_result(&fc, now, &r) && r.count == 1 && r.hz == UHF + 12500u && r.offset_hz == -100);
	feed(&fc, burst(0, 2000, 1000), UHF + 12500u, 230, false);
	CHECK(freq_check_result(&fc, now, &r) && r.count == 1 && r.offset_hz == 0);
	// A rejected sample in a new context still starts it: the old window doesn't come back
	feed(&fc, burst(0, 2000, 1000), UHF, 230, true);
	CHECK(!freq_check_result(&fc, now, &r));
	rx_carrier_sample_t q = { .source = RX_CARRIER_SYNC_LEVELS_Q4, .low = -1000 * 16, .high = 1200 * 16,
				  .age_us = 1000 };
	feed(&fc, burst(0, 2000, 1000), UHF, 230, false);
	CHECK(feed(&fc, q, UHF, 230, false) == FC_OK);
	CHECK(freq_check_result(&fc, now, &r) && r.count == 1);
	// Sync levels are already counts x 16: midpoint +100 counts, span 2200 counts
	CHECK(r.mid_q4 == 100 * 16 && r.span_q4 == 2200 * 16 && r.offset_hz == 100);
}

static void test_apply(void)
{
	CHECK(freq_check_apply_ppb(0, 0) == 0);
	CHECK(freq_check_apply_ppb(0, 1136) == 1140);
	CHECK(freq_check_apply_ppb(9990, 500) == 10000);	// clamped at +-10 ppm
	CHECK(freq_check_apply_ppb(-9990, -500) == -10000);
	CHECK(freq_check_apply_ppb(500, -500) == 0);
	CHECK(freq_check_apply_ppb(-2130, 4) == -2130);	// under half a step: no change
}

// A source saturating at +-1216 (an FD6818 measuring set-up): low and high as given
static rx_carrier_sample_t sat(int low, int high)
{
	return (rx_carrier_sample_t){ .source = RX_CARRIER_PHASE_EXTREMA, .low = (int16_t)low, .high = (int16_t)high,
				      .limit = 1216, .age_us = 500 };
}

// Out of range: over half the bursts clipped gives the way and a coarse figure from the free extreme, not a reading
// from the clean few
static void test_out_of_range(void)
{
	// 3205 mHz a count (u52 bench 6a), a typical span of 2042 counts; VHF a negative slope
	static const rx_carrier_cal_t dm[2] = {
		{ .mhz_per_count = 3205, .zero_q4 = 0, .span_q4 = 2042 * 16 },
		{ .mhz_per_count = -3205, .zero_q4 = 0, .span_q4 = 2042 * 16 },
	};
	freq_check_t fc;
	freq_check_result_t r;
	freq_check_init(&fc, dm);

	// The station 700 Hz below: the midpoint -218, the low extreme past the limit, the high one free at 803. Two clean
	// bursts that happened to swing less on the low side read biased high (-150): they don't count
	feed(&fc, sat(-900, 600), UHF, 0, false);
	feed(&fc, sat(-900, 600), UHF, 0, false);
	for (int i = 0; i < 6; i++) {
		CHECK(feed(&fc, sat(-1216, 803), UHF, 0, false) == FC_CLIPPED);
	}
	CHECK(freq_check_result(&fc, now, &r));
	CHECK(r.range == FC_RANGE_LOW && r.side == -1 && r.calibrated && r.conf == FC_CONF_NONE);
	CHECK(r.coarse && r.coarse_hz == -699 && r.coarse_ppb == -1588);	// -218 x 3.205 Hz; / 440 MHz

	// The same burst polled twice is one, clipped too
	freq_check_ctx_t ctx = { .now_ms = now, .hz = UHF, .trim_ppb = 0 };
	rx_carrier_sample_t s = sat(-1216, 803);
	CHECK(freq_check_add(&fc, &s, &ctx) == FC_CLIPPED);
	CHECK(freq_check_add(&fc, &s, &ctx) == FC_DUP);
	now += 60;

	// Half clipped is still in range: the clean ones make the reading
	freq_check_reset(&fc);
	for (int i = 0; i < 4; i++) {
		feed(&fc, sat(-1000, 1000), UHF, 0, false);
		feed(&fc, sat(-1216, 803), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.range == FC_RANGE_IN && r.mid_q4 == 0 && !r.coarse);

	// Too few bursts to call: nothing yet
	freq_check_reset(&fc);
	for (int i = 0; i < FREQ_CHECK_RANGE_MIN - 1; i++) {
		feed(&fc, sat(-1216, 803), UHF, 0, false);
	}
	CHECK(!freq_check_result(&fc, now, &r));

	// The high extreme on a negative slope: the midpoint high, the carrier low, the station below
	freq_check_reset(&fc);
	for (int i = 0; i < 5; i++) {
		feed(&fc, sat(-803, 1216), VHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.range == FC_RANGE_HIGH && r.side == -1 && r.coarse);
	CHECK(r.coarse_hz == -699);	// +218 counts at -3.205 Hz

	// Both extremes: too strong, no figure
	freq_check_reset(&fc);
	for (int i = 0; i < 5; i++) {
		feed(&fc, sat(-1216, 1216), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.range == FC_RANGE_BOTH && r.side == 0 && !r.coarse);

	// No typical span: the way, but no coarse figure; uncalibrated: neither
	static const rx_carrier_cal_t nospan[2] = { { .mhz_per_count = 3205 }, { 0 } };
	freq_check_init(&fc, nospan);
	for (int i = 0; i < 5; i++) {
		feed(&fc, sat(-1216, 803), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.range == FC_RANGE_LOW && r.side == -1 && !r.coarse);
	freq_check_init(&fc, uncal);
	for (int i = 0; i < 5; i++) {
		feed(&fc, sat(-1216, 803), UHF, 0, false);
	}
	CHECK(freq_check_result(&fc, now, &r) && r.range == FC_RANGE_LOW && r.side == 0 && !r.calibrated && !r.coarse);

	// Bursts leave the range test with the window
	now += FREQ_CHECK_WINDOW_MS + 1;
	CHECK(!freq_check_result(&fc, now, &r));
}

int main(void)
{
	now = 1000;
	test_uncalibrated();
	test_uhf_ppm();
	test_vhf_slope();
	test_rejects();
	test_robust();
	test_unsteady();
	test_window_and_context();
	test_apply();
	test_out_of_range();
	printf("freqCheckTest: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
	return failures != 0;
}
