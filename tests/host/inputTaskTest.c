// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The input task itself (core/input/input_task.c) on a fake board: the PTT edges one press gives the radio core, the
// key's own (radio_req_ptt_cal_key) and the merged one (radio_req_ptt_merged), scan by scan. The board, the clock, the
// radio core and the RTOS are faked; input_rtos/ holds the stand-in FreeRTOS headers
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "config.h"
#include "input/input.h"
#include "input/input_engine.h"
#include "radio/radio.h"
#include "debuglink/dlog.h"
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"

static int failures;
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

#define PTT_BIT	3
#define PTT	(1u << PTT_BIT)

// --- The board ---
static uint32_t phys;
static uint32_t scan_keys(void) { return phys; }
static const hal_input_t fake_input = { .scan = scan_keys };
static const keymap_entry_t fake_map[] = { { .bit = PTT_BIT, .short_action = ACT_PTT, .raw_edges = true } };
const board_t board = { .input = &fake_input, .keymap = fake_map, .keymap_len = 1 };

// --- The RTOS: a scan ends in vTaskDelayUntil, which sets up the next one from the script or leaves the task ---
static uint32_t clock_ms;
static void (*task_fn)(void *);
static jmp_buf task_end;
static void (*script)(int scan);
static int scan_no, scans;
uint32_t hal_millis(void) { return clock_ms; }
void hal_delay_ms(uint32_t ms) { clock_ms += ms; }
TickType_t xTaskGetTickCount(void) { return clock_ms; }
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks)
{
	*wake += ticks;
	clock_ms += ticks;
	if (++scan_no == scans)
		longjmp(task_end, 1);
	script(scan_no);
}
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, UBaseType_t prio, void *handle)
{
	(void)name; (void)stack; (void)arg; (void)prio; (void)handle;
	task_fn = fn;
	return pdTRUE;
}
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size) { (void)len; (void)size; return &clock_ms; }
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait) { (void)q; (void)item; (void)wait; return pdTRUE; }
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait) { (void)q; (void)item; (void)wait; return 0; }
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t q) { (void)q; return 0; }

// --- The radio core: the edges in the order they came ("c1" the key's own, "M1" merged with the key down, "m1"
// merged with it up) and, on the key's own edge, another task changing the PTT block ---
static char edges[80];
static int block_at_edge;	// 0/1: input_set_ptt_block on the key's next own press edge; -1: no change
static void edge(char kind, unsigned v)
{
	size_t n = strlen(edges);
	snprintf(edges + n, sizeof(edges) - n, "%s%c%u", n != 0 ? " " : "", kind, v);
}
bool radio_req_ptt_cal_key(uint8_t e)
{
	edge('c', e);
	if (e != INPUT_PTT_UP && block_at_edge >= 0) {
		input_set_ptt_block(block_at_edge != 0);
		block_at_edge = -1;
	}
	return true;
}
void radio_req_ptt_merged(bool down, bool key) { edge(key ? 'M' : 'm', down); }
void radio_req_monitor(bool down) { (void)down; }
void radio_req_monitor_held_up(void) {}
void radio_req_tone_burst_key(bool down) { (void)down; }
void radio_req_dtmf(char digit, bool down) { (void)digit; (void)down; }
bool radio_dtmf_ready(void) { return false; }
void radio_req_zone_pos(uint16_t pos) { (void)pos; }
bool radio_get_zone_pos(uint16_t *zone, uint16_t *pos, uint16_t *size) { (void)zone; (void)pos; (void)size; return false; }
void dlog(const char *fmt, ...) { (void)fmt; }

// The task from its start for n scans, every key up on the first; s sets the keys before each later scan
static void run(void (*s)(int scan), int n)
{
	edges[0] = 0;
	phys = 0;
	script = s;
	scan_no = 0;
	scans = n;
	clock_ms += 1000;	// clear of the run before (the gap after an injected key)
	input_start();
	if (setjmp(task_end) == 0)
		task_fn(NULL);
}

// The user's key down in scans 1 to 5
static void press(int scan)
{
	phys = scan >= 1 && scan <= 5 ? PTT : 0u;
}

// Review of c156d58fd, finding 2: another task sets the PTT block (the keypad lock) between the key's own edge and the
// merged one. A press goes by the block its scan began with: both edges, or the blocked one alone
static void test_block_changes_in_scan(void)
{
	block_at_edge = -1;
	input_set_ptt_block(false);
	run(press, 10);
	CHECK(strcmp(edges, "c1 M1 c0 m0") == 0);
	block_at_edge = 1;
	run(press, 10);
	CHECK(block_at_edge == -1 && strcmp(edges, "c1 M1 c0 m0") == 0);
	// Blocked from the next press on
	run(press, 10);
	CHECK(strcmp(edges, "c3 c0 m0") == 0);
	// And the block lifted in between: the press told as blocked keys nothing
	block_at_edge = 0;
	run(press, 10);
	CHECK(block_at_edge == -1 && strcmp(edges, "c3 c0 m0") == 0);
	run(press, 10);
	CHECK(strcmp(edges, "c1 M1 c0 m0") == 0);
}

// Finding 3: an injected press (scans 5 on) with the key's contact bouncing for one scan, on the scan whose merged
// edge it is. No press of the user's: the merged edge doesn't say the key is down
static int bounce_at;
static void inject_bounce(int scan)
{
	if (scan == 5)
		CHECK(input_inject_keys(PTT, 100) == INPUT_INJ_OK);
	phys = scan == bounce_at ? PTT : 0u;
}

// The key held (scans 1 to 9) with its contact open for scan 6 alone: one press
static void held_bounce(int scan)
{
	phys = scan >= 1 && scan <= 9 && scan != 6 ? PTT : 0u;
}

static void test_bounce(void)
{
	for (bounce_at = 3; bounce_at < 12; bounce_at++) {
		run(inject_bounce, 30);
		CHECK(strcmp(edges, "m1 m0") == 0);
	}
	run(held_bounce, 14);
	CHECK(strcmp(edges, "c1 M1 c0 m0") == 0);
}

int main(void)
{
	test_block_changes_in_scan();
	test_bounce();
	printf("input task: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
