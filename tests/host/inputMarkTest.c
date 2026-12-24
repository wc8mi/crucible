// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mark a PTT press carries from the input task to the radio (core/input/input_task.c, radio_press_mark): the one
// from before the key can have gone down, or from when the host asked for it, however late the scans run
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "input/input_task.c"

static int failures;
#define CHECK(c) do { if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

// ---- the radio core ----
static uint32_t mark = 1;
static unsigned downs, ups;
static uint32_t down_mark;
static unsigned burst_downs, burst_ups;
static uint32_t burst_mark;
#if CONFIG_PA_LEVEL_GUIDE
static unsigned cal_downs, cal_ups;
#endif
static bool on_air;		// the press the radio has is on the air
bool radio_press_on_air(radio_press_source_t source) { (void)source; return on_air; }
uint32_t radio_press_mark(void) { return mark; }
void radio_req_press(radio_press_source_t source, bool down, uint32_t m)
{
	if (source == RADIO_PRESS_KEY) {
		downs += down;
		ups += !down;
		down_mark = down ? m : down_mark;
	} else if (source == RADIO_PRESS_BURST_KEY) {
		burst_downs += down;
		burst_ups += !down;
		burst_mark = down ? m : burst_mark;
#if CONFIG_PA_LEVEL_GUIDE
	} else if (source == RADIO_PRESS_CAL_KEY) {
		cal_downs += down;
		cal_ups += !down;
#endif
	}
}
void radio_req_monitor(bool down) { (void)down; }
void radio_req_monitor_held_up(void) {}
bool radio_get_zone_pos(uint16_t *zone, uint16_t *at, uint16_t *size) { (void)zone; (void)at; (void)size; return false; }
void radio_req_zone_pos(uint16_t pos) { (void)pos; }
void radio_req_dtmf(char digit, bool down) { (void)digit; (void)down; }
bool radio_dtmf_ready(void) { return false; }
void dlog(const char *fmt, ...) { (void)fmt; }

// ---- the kernel: the task runs one scan at a time ----
static uint32_t now;
static jmp_buf scanned;
static TaskFunction_t task;
uint32_t hal_millis(void) { return now; }
void hal_delay_ms(uint32_t ms) { now += ms; }
TickType_t xTaskGetTickCount(void) { return now; }
BaseType_t xTaskCreate(void (*t)(void *), const char *name, uint32_t stack, void *arg, UBaseType_t priority, void *handle)
{
	(void)name; (void)stack; (void)arg; (void)priority; (void)handle;
	task = t;
	return pdPASS;
}
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks)
{
	(void)wake; (void)ticks;
	longjmp(scanned, 1);
}
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size) { (void)len; (void)size; return &task; }
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait) { (void)q; (void)item; (void)wait; return pdTRUE; }
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait) { (void)q; (void)item; (void)wait; return 0; }
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { (void)q; return 0; }

// ---- the board ----
#define PTT	(1u << 4)
#define PTT2	(1u << 5)
#define BURST	(1u << 6)
#define OK	(1u << 0)
static uint32_t held;
static uint32_t fake_scan(void) { return held; }
static const hal_input_t fake_input = { .scan = fake_scan };
static const keymap_entry_t keys[] = {
	{ 0, ACT_SELECT, ACT_SELECT, false, false, 0 },
	{ 4, ACT_PTT, ACT_PTT, true, false, 0 },
	{ 5, ACT_PTT, ACT_PTT, true, false, 0 },	// a hand microphone's
	{ 6, ACT_TONE_BURST, ACT_TONE_BURST, true, false, 0 },
};
const board_t board = { .input = &fake_input, .keymap = keys, .keymap_len = 4 };

static void scan(unsigned n)
{
	while (n-- > 0) {
		if (setjmp(scanned) == 0) {
			task(NULL);
		}
		now += INPUT_SCAN_MS;
	}
}

static void rest(void)
{
	held = 0;
	(void)input_inject_ptt(false, 0);
	input_inject_release(~0u);
	scan(40);
	mark++;
	scan(4);
	downs = ups = burst_downs = burst_ups = 0;
	on_air = false;
}

// ---- several holds at once ----
enum { BY_KEY, BY_MIC, BY_HOST_KEY, BY_HOST_PTT, WAYS };

static void hold(unsigned way, bool down)
{
	switch (way) {
	case BY_KEY: held = down ? held | PTT : held & ~PTT; break;
	case BY_MIC: held = down ? held | PTT2 : held & ~PTT2; break;
	case BY_HOST_KEY:
		if (down) {
			CHECK(input_inject_keys(PTT, 5000) == INPUT_INJ_OK);
		} else {
			input_inject_release(PTT);
		}
		break;
	default: CHECK(input_inject_ptt(down, 5000) == INPUT_INJ_OK); break;
	}
}

// TX inhibit on; pressed under it (a hold made then), or not; and off again
static void inhibit(int way)
{
	uint32_t next = mark + 1u;
	mark = 0;
	scan(6);
	if (way >= 0) {
		hold((unsigned)way, true);
		scan(6);
	}
	mark = next;
	scan(6);
}

// Another key the host holds over TX inhibit, or pressed under it: a PTT press made afterwards counts, whoever makes it
static void test_other_key(void)
{
	for (unsigned under = 0; under < 2; under++) {
		for (unsigned way = 0; way < WAYS; way++) {
			if (way == BY_HOST_KEY) {
				continue;	// the host holds one set of keys at a time
			}
			rest();
			if (under == 0) {
				CHECK(input_inject_keys(OK, 5000) == INPUT_INJ_OK);
				scan(6);
			}
			uint32_t next = mark + 1u;
			mark = 0;
			scan(6);
			if (under != 0) {
				CHECK(input_inject_keys(OK, 5000) == INPUT_INJ_OK);
				scan(6);
			}
			mark = next;
			scan(6);
			CHECK(downs == 0);
			hold(way, true);
			scan(6);
			CHECK(downs == 1 && down_mark == mark && ups == 0);
			input_inject_release(OK);
			scan(6);
			CHECK(downs == 1 && ups == 0);
			hold(way, false);
			scan(6);
			CHECK(ups == 1);
		}
	}
}

// One PTT held over TX inhibit, or pressed under it, and another pressed after it: the second counts and lasts as long
// as it is held, the first neither keys nor keeps the transmission up
static void test_stale_and_fresh(void)
{
	for (unsigned a = 0; a < WAYS; a++) {
		for (unsigned b = 0; b < WAYS; b++) {
			for (unsigned c = 0; c < 4 && a != b; c++) {
				rest();
				if ((c & 1) != 0) {
					inhibit((int)a);
				} else {
					hold(a, true);
					scan(6);
					inhibit(-1);
				}
				CHECK(downs == 1 && down_mark != mark);
				hold(b, true);
				scan(6);
				CHECK(downs == 2 && down_mark == mark && ups == 1);
				hold((c & 2) != 0 ? a : b, false);
				scan(6);
				CHECK(downs == 2 && ups == ((c & 2) != 0 ? 1u : 2u));	// the stale one's end isn't one
				hold((c & 2) != 0 ? b : a, false);
				scan(6);
				CHECK(downs == 2 && ups == 2);
				hold(a, true);
				scan(6);
				CHECK(downs == 3 && down_mark == mark);
			}
			if (a == b) {
				continue;
			}
			// On the air when TX inhibit came: it goes on, and so with the second one
			rest();
			hold(a, true);
			scan(6);
			on_air = true;
			inhibit(-1);
			hold(b, true);
			scan(6);
			CHECK(downs == 1 && ups == 0);
			hold(a, false);
			scan(6);
			CHECK(downs == 1 && ups == 0);
			hold(b, false);
			scan(6);
			CHECK(downs == 1 && ups == 1);
			// ... and one pressed under TX inhibit doesn't keep it up
			rest();
			hold(a, true);
			scan(6);
			on_air = true;
			inhibit((int)b);
			CHECK(downs == 1 && ups == 0);
			hold(a, false);
			scan(6);
			CHECK(downs == 1 && ups == 1);
			// Two that count are one press until both end
			rest();
			hold(a, true);
			scan(6);
			hold(b, true);
			scan(6);
			hold(a, false);
			scan(6);
			CHECK(downs == 1 && ups == 0);
			hold(b, false);
			scan(6);
			CHECK(downs == 1 && ups == 1);
		}
	}
}

// PTT blocked (the UI's lock): a hold from then doesn't spoil one made after it
static void test_blocked(void)
{
	rest();
	input_set_ptt_block(true);
	hold(BY_HOST_PTT, true);
	scan(6);
	CHECK(downs == 0);
	input_set_ptt_block(false);
	scan(6);
	CHECK(downs == 0);
	held = PTT;
	scan(6);
	CHECK(downs == 1 && down_mark == mark);
	hold(BY_HOST_PTT, false);
	scan(6);
	held = 0;
	scan(6);
	CHECK(downs == 1 && ups >= 1);
}

// The tone burst key has its own holds: a PTT from before TX inhibit isn't one of them, nor the other way round
static void test_burst(void)
{
#if CONFIG_FM_TX_TONES
	rest();
	hold(BY_HOST_PTT, true);
	scan(6);
	inhibit(-1);
	held = BURST;
	scan(6);
	CHECK(burst_downs == 1 && burst_mark == mark && burst_ups == 0);
	held = 0;
	scan(6);
	CHECK(burst_ups == 1 && downs == 1 && ups == 0);
	rest();
	CHECK(input_inject_keys(BURST | OK, 5000) == INPUT_INJ_OK);
	scan(6);
	inhibit(-1);
	CHECK(burst_downs == 1 && burst_mark != mark);
	held = PTT;
	scan(6);
	CHECK(downs == 1 && down_mark == mark);
	held = PTT | BURST;
	scan(6);
	CHECK(burst_downs == 2 && burst_mark == mark && burst_ups == 1);
	held = PTT;
	scan(6);
	CHECK(burst_ups == 2);
#endif
}

// Let go and pressed again between two scans is a new press
static void test_between_scans(void)
{
	rest();
	hold(BY_HOST_PTT, true);
	scan(6);
	inhibit(-1);
	hold(BY_HOST_PTT, false);
	hold(BY_HOST_PTT, true);
	scan(6);
	CHECK(downs == 2 && down_mark == mark && ups == 1);
}

// A hold from before TX inhibit that arrives late, after a press made since it is over: refused, and the next press
// counts all the same
static void test_late_hold(void)
{
	rest();
	hold(BY_KEY, true);
	scan(6);
	hold(BY_KEY, false);
	scan(6);
	CHECK(downs == 1 && down_mark == mark && ups == 1);
	uint32_t current = mark;
	mark = current - 1u;
	hold(BY_HOST_PTT, true);
	mark = current;
	scan(6);
	CHECK(downs == 2 && down_mark == 0 && ups == 1);
	hold(BY_KEY, true);
	scan(6);
	CHECK(downs == 3 && down_mark == mark && ups == 2);
	hold(BY_KEY, false);
	scan(6);
	CHECK(downs == 3 && ups == 3);
}

#if CONFIG_PA_LEVEL_GUIDE
// The calibration sees the radio's own key alone
static void test_cal_key(void)
{
	rest();
	cal_downs = cal_ups = 0;
	hold(BY_HOST_PTT, true);
	scan(6);
	CHECK(cal_downs == 0);
	held = PTT;
	scan(6);
	held = 0;
	scan(6);
	CHECK(cal_downs == 1 && cal_ups == 1 && ups == 0);
	hold(BY_HOST_PTT, false);
	scan(6);
	hold(BY_HOST_KEY, true);	// the same with the host holding the key itself
	scan(6);
	CHECK(cal_downs == 1);
	held = PTT;
	scan(6);
	held = 0;
	scan(6);
	CHECK(cal_downs == 2 && cal_ups == 2);
}
#endif

int main(void)
{
	input_start();
	scan(4);

	// A press while it is allowed carries the mark, once
	rest();
	held = PTT;
	scan(20);
	CHECK(downs == 1 && down_mark == mark);
	held = 0;
	scan(4);
	CHECK(ups == 1);

	// TX inhibit on and off between any two of the scans that find the press: not the mark there is now
	for (unsigned at = 0; at < 2; at++) {
		rest();
		held = PTT;
		scan(at);
		mark++;
		scan(4 - at);
		CHECK(downs == 1 && down_mark != mark);
	}
	// Pressed under it, found as it ends
	rest();
	uint32_t next = mark + 1u;
	mark = 0;
	scan(4);
	held = PTT;
	scan(1);
	mark = next;
	scan(4);
	CHECK(downs == 1 && down_mark != mark);
	held = 0;
	scan(4);
	held = PTT;
	scan(4);
	CHECK(downs == 2 && down_mark == mark);		// released and pressed again

	// The host's PTT: from when it asked. Asked again while held, it is the same press
	for (unsigned c = 0; c < 3; c++) {
		rest();
		CHECK(input_inject_ptt(true, 5000) == INPUT_INJ_OK);
		if (c > 0) {
			mark++;			// before a scan sees it
		}
		if (c > 1) {
			CHECK(input_inject_ptt(true, 5000) == INPUT_INJ_OK);
		}
		scan(6);
		CHECK(downs == 1 && (down_mark == mark) == (c == 0));
		(void)input_inject_ptt(false, 0);
		scan(4);
		(void)input_inject_ptt(true, 5000);
		scan(6);
		CHECK(ups == 1 && downs == 2 && down_mark == mark);
	}
	// The same as a key held by the host
	for (unsigned c = 0; c < 2; c++) {
		rest();
		CHECK(input_inject_keys(PTT, 500) == INPUT_INJ_OK);
		mark += c;
		scan(6);
		CHECK(downs == 1 && (down_mark == mark) == (c == 0));
	}
	// Another key the host holds doesn't matter to a press made after it
	rest();
	CHECK(input_inject_keys(OK, 1000) == INPUT_INJ_OK);
	held = PTT;
	scan(6);
	CHECK(downs == 1 && down_mark == mark);

	test_other_key();
	test_stale_and_fresh();
	test_blocked();
	test_burst();
	test_between_scans();
	test_late_hold();
#if CONFIG_PA_LEVEL_GUIDE
	test_cal_key();
#endif

	printf("inputMarkTest: %s\n", failures == 0 ? "passed" : "FAILED");
	return failures != 0;
}
