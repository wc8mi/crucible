// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch (ADR 015): five fixed slots, pin/unpin without compact, pack/unpack, signal memory.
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

static void test_pin_unpin_sparse(void)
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
	CHECK(quickwatch_pin_channel(&qw, 0, 0, 1) < 0);	// duplicate
	// Clear slot 1: slots 0,2,3,4 stay numbered; gap at 1
	CHECK(quickwatch_unpin_at(&qw, 1));
	CHECK(quickwatch_count(&qw) == 4);
	CHECK(qw.pin[1].kind == QUICKWATCH_EMPTY);
	CHECK(qw.pin[0].number == 1 && qw.pin[2].kind == QUICKWATCH_VFO);
	CHECK(quickwatch_find_channel(&qw, 2) < 0);
	CHECK(quickwatch_find_channel(&qw, 1) == 0);
	// Lowest free is the gap
	CHECK(quickwatch_pin_channel(&qw, 2, 0, 5) == 1);
	CHECK(qw.pin[1].number == 5);
	CHECK(quickwatch_unpin_vfo(&qw, 145500000u));
	CHECK(qw.pin[2].kind == QUICKWATCH_EMPTY);
	CHECK(quickwatch_count(&qw) == 4);
	quickwatch_clear(&qw);
	CHECK(quickwatch_count(&qw) == 0);
}

static void test_next_gaps(void)
{
	quickwatch_t qw;
	quickwatch_clear(&qw);
	CHECK(quickwatch_next(&qw, 0) < 0);
	CHECK(quickwatch_set_channel(&qw, 0, 0, 0, 10) == 0);
	CHECK(quickwatch_set_channel(&qw, 2, 0, 1, 11) == 2);
	CHECK(quickwatch_set_channel(&qw, 4, 0, 2, 12) == 4);
	CHECK(quickwatch_next(&qw, 0) == 2);
	CHECK(quickwatch_next(&qw, 2) == 4);
	CHECK(quickwatch_next(&qw, 4) == 0);
	CHECK(quickwatch_next_skip(&qw, 0, 2) == 4);
	CHECK(quickwatch_first_filled(&qw, 1) == 2);
}

static void test_pack_unpack_gaps(void)
{
	quickwatch_t qw, out;
	uint8_t rec[QUICKWATCH_REC_LEN];
	quickwatch_clear(&qw);
	CHECK(quickwatch_set_channel(&qw, 0, 3, 7, 42) == 0);
	CHECK(quickwatch_set_vfo(&qw, 2, 1, 446000000u, 2) == 2);
	CHECK(quickwatch_pack(&qw, rec, sizeof rec) == QUICKWATCH_REC_LEN);
	quickwatch_unpack(&out, rec, QUICKWATCH_REC_LEN);
	CHECK(out.count == 2);
	CHECK(out.pin[0].kind == QUICKWATCH_CHANNEL && out.pin[0].number == 42);
	CHECK(out.pin[1].kind == QUICKWATCH_EMPTY);
	CHECK(out.pin[2].kind == QUICKWATCH_VFO && out.pin[2].rx_hz == 446000000u);
	CHECK(out.sig[0].peak == 0 && out.sig[0].heard_ms == 0);
	// Dense legacy record (slots 0..1 filled, rest zero) still unpacks
	quickwatch_clear(&qw);
	CHECK(quickwatch_pin_channel(&qw, 1, 2, 9) == 0);
	CHECK(quickwatch_pin_channel(&qw, 1, 3, 10) == 1);
	CHECK(quickwatch_pack(&qw, rec, sizeof rec) == QUICKWATCH_REC_LEN);
	quickwatch_unpack(&out, rec, QUICKWATCH_REC_LEN);
	CHECK(out.count == 2 && out.pin[0].number == 9 && out.pin[1].number == 10);
}

static void test_signal_memory(void)
{
	quickwatch_t qw;
	quickwatch_clear(&qw);
	CHECK(quickwatch_set_channel(&qw, 0, 0, 0, 1) == 0);
	CHECK(quickwatch_set_channel(&qw, 2, 0, 1, 2) == 2);
	quickwatch_note_signal(&qw, 0, 10, 1000);
	quickwatch_note_interference(&qw, 2, 40);
	CHECK(qw.sig[0].peak == 10 && qw.sig[0].live_dim == 0);
	CHECK(qw.sig[2].live == 40 && qw.sig[2].live_dim == 1 && qw.sig[2].peak == 0);
	quickwatch_note_signal(&qw, 2, 20, 1200);
	CHECK(qw.sig[2].peak == 20 && qw.sig[2].live_dim == 0 && qw.sig[2].heard_ms == 1200);
	CHECK(quickwatch_bar_steps(0) == 0);
	CHECK(quickwatch_bar_steps(80) == QUICKWATCH_BAR_STEPS);
	quickwatch_note_quiet(&qw, 0, 20);
	CHECK(qw.sig[0].floor == 20);
	CHECK(quickwatch_bar_steps_floor(20, 20) == 0);	// at the floor: empty bar
	CHECK(quickwatch_bar_steps_floor(60, 20) > 0);	// above the floor fills
	CHECK(quickwatch_fade_age(&qw.sig[2], 1200) == QW_FADE_RECENT);
	quickwatch_clear_live(&qw, 2);
	CHECK(qw.sig[2].live == 0 && qw.sig[2].peak == 20);
	CHECK(quickwatch_unpin_at(&qw, 0));
	CHECK(qw.count == 1 && qw.pin[0].kind == QUICKWATCH_EMPTY && qw.pin[2].number == 2);
	CHECK(quickwatch_swap(&qw, 2, 4) == false);	// 4 empty
	CHECK(quickwatch_set_channel(&qw, 4, 0, 0, 99) == 4);
	CHECK(quickwatch_swap(&qw, 2, 4));
	CHECK(qw.pin[2].number == 99 && qw.pin[4].number == 2);
}

int main(void)
{
	test_pin_unpin_sparse();
	test_next_gaps();
	test_pack_unpack_gaps();
	test_signal_memory();
	printf("# quickwatchTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures ? 1 : 0;
}
#endif
