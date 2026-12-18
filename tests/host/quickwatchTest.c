// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch Stage 1 (u247): pin, unpin, five-cap, pack/unpack. No radio.
#include <stdio.h>
#include <string.h>
#include "config.h"
#include "radio/quickwatch.h"

static int failures;
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#if !CONFIG_QUICK_WATCH
int main(void)
{
	printf("# quickwatchTest: skipped (CONFIG_QUICK_WATCH=0)\n");
	return 0;
}
#else

static void test_pin_unpin_cap(void)
{
	quickwatch_t qw;
	quickwatch_clear(&qw);
	CHECK(quickwatch_count(&qw) == 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 0, 1) == 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 1, 2) == 1);
	CHECK(quickwatch_pin_vfo(&qw, 0, 145500000u, 0) == 2);
	CHECK(quickwatch_pin_channel(&qw, 1, 0, 3) == 3);
	CHECK(quickwatch_pin_channel(&qw, 1, 1, 4) == 4);
	CHECK(quickwatch_count(&qw) == 5);
	CHECK(quickwatch_pin_channel(&qw, 2, 0, 5) < 0);	// full
	CHECK(quickwatch_pin_vfo(&qw, 0, 146000000u, 0) < 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 0, 1) < 0);	// duplicate
	CHECK(quickwatch_unpin_channel(&qw, 2));
	CHECK(quickwatch_count(&qw) == 4);
	CHECK(quickwatch_find_channel(&qw, 2) < 0);
	CHECK(quickwatch_find_channel(&qw, 1) == 0);
	CHECK(quickwatch_unpin_vfo(&qw, 145500000u));
	CHECK(quickwatch_count(&qw) == 3);
	CHECK(quickwatch_pin_channel(&qw, 2, 0, 5) == 3);	// room again
	CHECK(quickwatch_unpin_at(&qw, 0));
	CHECK(quickwatch_count(&qw) == 3);
	quickwatch_clear(&qw);
	CHECK(quickwatch_count(&qw) == 0);
}

static void test_next_wrap(void)
{
	quickwatch_t qw;
	quickwatch_clear(&qw);
	CHECK(quickwatch_next(&qw, 0) < 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 0, 10) == 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 1, 11) == 1);
	CHECK(quickwatch_next(&qw, 0) == 1);
	CHECK(quickwatch_next(&qw, 1) == 0);
}

static void test_pack_unpack(void)
{
	quickwatch_t qw, out;
	uint8_t rec[QUICKWATCH_REC_LEN];
	quickwatch_clear(&qw);
	CHECK(quickwatch_pin_channel(&qw, 3, 7, 42) == 0);
	CHECK(quickwatch_pin_vfo(&qw, 1, 446000000u, 2) == 1);
	CHECK(quickwatch_pack(&qw, rec, sizeof rec) == QUICKWATCH_REC_LEN);
	quickwatch_unpack(&out, rec, QUICKWATCH_REC_LEN);
	CHECK(out.count == 2);
	CHECK(out.pin[0].kind == QUICKWATCH_CHANNEL && out.pin[0].number == 42 &&
	      out.pin[0].zone == 3 && out.pin[0].pos == 7);
	CHECK(out.pin[1].kind == QUICKWATCH_VFO && out.pin[1].rx_hz == 446000000u &&
	      out.pin[1].pos == 1 && out.pin[1].mode == 2);
	// Signal memory is runtime only: pack/unpack leaves peaks cleared
	CHECK(out.sig[0].peak == 0 && out.sig[0].heard_ms == 0);
}

static void test_signal_memory(void)
{
	quickwatch_t qw;
	quickwatch_clear(&qw);
	CHECK(quickwatch_pin_channel(&qw, 0, 0, 1) == 0);
	CHECK(quickwatch_pin_channel(&qw, 0, 1, 2) == 1);
	quickwatch_note_signal(&qw, 0, 10, 1000);
	quickwatch_note_signal(&qw, 0, 5, 1100);	// weaker: peak stays, live updates
	CHECK(qw.sig[0].peak == 10 && qw.sig[0].live == 5);
	quickwatch_note_signal(&qw, 0, 20, 1200);	// stronger
	CHECK(qw.sig[0].peak == 20 && qw.sig[0].heard_ms == 1200 && qw.sig[0].live == 20);
	CHECK(qw.sig[1].peak == 0 && qw.sig[1].heard_ms == 0);
	CHECK(quickwatch_bar_steps(0) == 0);
	CHECK(quickwatch_bar_steps(1) >= 1 && quickwatch_bar_steps(80) == QUICKWATCH_BAR_STEPS);
	CHECK(quickwatch_fade_age(&qw.sig[0], 1200) == QW_FADE_RECENT);
	CHECK(quickwatch_fade_age(&qw.sig[0], 1200 + QUICKWATCH_FADE_RECENT_MS) == QW_FADE_OLDER);
	CHECK(quickwatch_fade_age(&qw.sig[0], 1200 + QUICKWATCH_FADE_OLDER_MS) == QW_FADE_NONE);
	quickwatch_clear_live(&qw, 0);
	CHECK(qw.sig[0].live == 0 && qw.sig[0].peak == 20);
	CHECK(quickwatch_next_skip(&qw, 0, 0) == 1);
	CHECK(quickwatch_next_skip(&qw, 1, 1) == 0);
	CHECK(quickwatch_unpin_at(&qw, 0));
	CHECK(qw.count == 1 && qw.pin[0].number == 2);
	CHECK(qw.sig[0].peak == 0);	// compact clears moved slot's leftover
}

int main(void)
{
	test_pin_unpin_cap();
	test_next_wrap();
	test_pack_unpack();
	test_signal_memory();
	printf("# quickwatchTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures ? 1 : 0;
}
#endif
