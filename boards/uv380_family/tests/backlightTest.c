// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// UV380 family backlight PWM (backlight_uvf.h): a rate the backlight follows, with the pin held steady while
// transmitting or playing receive audio (#330, #759). The backlight stage stays lit about 38 us after the pin falls, so
// the compare is shortened by that tail: pulse plus tail is the brightness asked for, where the period allows.
#include <stdio.h>
#include <stdlib.h>
#include "backlight_uvf.h"
#include "radio/battery.h"
#include "fuzz.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	// The rate: exact in timer counts, within the 16-bit counter, one the backlight stage follows (40 kHz barely
	// dimmed the panel) and still above visible flicker
	CHECK(UVF_BL_TIMER_HZ % UVF_BL_PWM_HZ == 0);
	CHECK(UVF_BL_PERIOD == 36000u);
	CHECK(UVF_BL_PERIOD - 1 <= 0xFFFFu);
	CHECK(UVF_BL_PWM_HZ >= 1000u && UVF_BL_PWM_HZ <= 5000u);
	// The tail in timer counts: 38 us at 72 MHz, a small share of the period
	CHECK(UVF_BL_TAIL == 2736u);
	CHECK(UVF_BL_TAIL * 10u < UVF_BL_PERIOD);
	// Equivalence partitions: off, too low for the tail (one count), a middle level, fully on, values above 100
	CHECK(uvf_bl_compare(0, false) == 0);
	CHECK(uvf_bl_compare(5, false) == 1);	// the idle dim floor: 1800 counts lit is under the tail
	CHECK(uvf_bl_compare(10, false) == 3600u - 2736u);
	CHECK(uvf_bl_compare(50, false) == 18000u - 2736u);
	CHECK(uvf_bl_compare(100, false) == UVF_BL_PERIOD);
	CHECK(uvf_bl_compare(255, false) == UVF_BL_PERIOD);
	// Boundary values around the tail: 7 % (2520 counts) is under it (one count), 8 % (2880) the first level above it,
	// 99 % still PWM
	CHECK(uvf_bl_compare(7, false) == 1);
	CHECK(uvf_bl_compare(8, false) == 2880u - 2736u);
	CHECK(uvf_bl_compare(99, false) == 35640u - 2736u);
	CHECK(uvf_bl_compare(99, false) < UVF_BL_PERIOD);
	// Every Brightness setting and idle dim level from 10 % up: pulse plus tail is its exact share of the period
	for (unsigned b = 10; b <= 95; b += 5)
		CHECK((uvf_bl_compare((uint8_t)b, false) + UVF_BL_TAIL) * 100u == b * UVF_BL_PERIOD);
	// Transmit or receive audio: every lit level is the steady pin, never a pulse (#759: one count left some panels
	// dark), and off stays off
	for (unsigned p = 1; p <= 255; p++)
		CHECK(uvf_bl_compare((uint8_t)p, true) == UVF_BL_PERIOD);
	CHECK(uvf_bl_compare(0, true) == 0);
	// Keep brightness (off by default): the pin is held only in TX or RX audio with the setting off
	for (unsigned s = 0; s < 8; s++) {
		bool tx = (s & 1u) != 0, rx = (s & 2u) != 0, keep = (s & 4u) != 0;
		CHECK(uvf_bl_quiet(tx, rx, keep) == ((tx || rx) && !keep));
	}
	CHECK(uvf_bl_compare(10, uvf_bl_quiet(false, true, true)) == 3600u - UVF_BL_TAIL);	// on: 10 % in RX
	CHECK(uvf_bl_compare(10, uvf_bl_quiet(true, false, true)) == 3600u - UVF_BL_TAIL);	// and in TX
	CHECK(uvf_bl_compare(10, uvf_bl_quiet(false, true, false)) == UVF_BL_PERIOD);	// off: as before
	// Exhaustive over the input type: monotonic, within the period, lit stays lit, steady only at 100+, and wherever
	// the tail fits, pulse plus tail is the exact share
	unsigned prev = 0;
	for (unsigned p = 0; p <= 255; p++) {
		unsigned c = uvf_bl_compare((uint8_t)p, false);
		CHECK(c >= prev);
		CHECK(c <= UVF_BL_PERIOD);
		CHECK((p == 0) == (c == 0));
		CHECK((p >= 100) == (c == UVF_BL_PERIOD));
		if (p > 0 && p < 100 && p * UVF_BL_PERIOD / 100u > UVF_BL_TAIL)
			CHECK(c + UVF_BL_TAIL == p * UVF_BL_PERIOD / 100u);
		prev = c;
	}
	// Seeded property: for any two levels in either state, the brighter never gets a shorter pulse, and the quiet
	// state is never dimmer than idle
	fuzz_t f;
	fuzz_init(&f, 0xB1);
	for (long i = 0; i < fuzz_iters(2000); i++) {
		uint8_t a = (uint8_t)fuzz_below(&f, 256), b = (uint8_t)fuzz_below(&f, 256);
		bool quiet = fuzz_below(&f, 2) != 0;
		if (a <= b)
			CHECK(uvf_bl_compare(a, quiet) <= uvf_bl_compare(b, quiet));
		else
			CHECK(uvf_bl_compare(a, quiet) >= uvf_bl_compare(b, quiet));
		CHECK(uvf_bl_compare(a, true) >= uvf_bl_compare(a, false));
	}
	// 10% brightness idle -> RX -> TX -> idle sequences with Backlight Dim/Off = Never vs timed dimming:
	// the UI's requested percentage (batt_backlight_pct) stays <= 10%, while UV380 hardware holds the pin steady high
	// (UVF_BL_PERIOD = 100%) during rx_open or TX whenever lit, and restores 10% PWM (864 counts + 2736 tail) on idle.
	const uint16_t cmp_10pct = 3600u - UVF_BL_TAIL;
	// Backlight Dim/Off = Never (0, 0): 10% idle (short or long) -> 100% RX -> 10% idle -> 100% TX -> 10% idle
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 0u, BATT_OK), false) == cmp_10pct);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 300000u, BATT_OK), false) == cmp_10pct);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 0u, BATT_OK), true) == UVF_BL_PERIOD);	// active RX
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 0u, BATT_OK), false) == cmp_10pct);	// back to idle
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 0u, BATT_OK), true) == UVF_BL_PERIOD);	// active TX
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 0u, 0u, 300000u, BATT_OK), false) == cmp_10pct);	// idle again
	// Timed dimming + off (30s/2m): active idle 10% -> dimmed 5% (1 count + tail) -> off 0% -> RX/TX wakes to 100% -> idle 10%
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 0u, BATT_OK), false) == cmp_10pct);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 30000u, BATT_OK), false) == 1u);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 120000u, BATT_OK), false) == 0u);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 120000u, BATT_OK), true) == 0u);	// off stays off
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 0u, BATT_OK), true) == UVF_BL_PERIOD);	// RX/TX wakes & overrides
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 120u, 0u, BATT_OK), false) == cmp_10pct);	// back to idle
	// Timed dim-only (30s/dim): dims to 5% (1 count + tail), never off, RX/TX overrides to 100% then restores 10%
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 0u, 300000u, BATT_OK), false) == 1u);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 0u, 0u, BATT_OK), true) == UVF_BL_PERIOD);
	CHECK(uvf_bl_compare(batt_backlight_pct(10u, 30u, 0u, 0u, BATT_OK), false) == cmp_10pct);
	printf("backlightTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
