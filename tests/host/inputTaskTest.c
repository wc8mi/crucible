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
uint32_t radio_press_mark(void) { return mark; }
void radio_req_press(radio_press_source_t source, bool down, uint32_t m)
{
	if (source == RADIO_PRESS_KEY) {
		downs += down;
		ups += !down;
		down_mark = down ? m : down_mark;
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
#define OK	(1u << 0)
static uint32_t held;
static uint32_t fake_scan(void) { return held; }
static const hal_input_t fake_input = { .scan = fake_scan };
static const keymap_entry_t keys[] = {
	{ 0, ACT_SELECT, ACT_SELECT, false, false, 0 },
	{ 4, ACT_PTT, ACT_PTT, true, false, 0 },
};
const board_t board = { .input = &fake_input, .keymap = keys, .keymap_len = 2 };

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
	downs = ups = 0;
}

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

	printf("inputTaskTest: %s\n", failures == 0 ? "passed" : "FAILED");
	return failures != 0;
}
