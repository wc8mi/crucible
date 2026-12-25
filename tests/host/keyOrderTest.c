// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of the keys and PTT at the input task (docs/spec/radio-features.md, Keys pressed just before PTT): the
// real input_task.c over a queue of its own length, a UI that stalls, and what each PTT press carries when it goes to
// the radio core. The task runs one scan at a time: vTaskDelayUntil() ends each of them (longjmp).
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../../core/input/input_task.c"

static unsigned checks, fails;
#define CHECK(c) do { checks++; if (!(c)) { fails++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)

// --- FreeRTOS, as much of it as the input task uses ---

static input_event_t ring[64];
static unsigned ring_len, ring_n, critical, suspended;
static void (*task_fn)(void *);
static jmp_buf scan_done;

// Another task runs wherever the input task lets it, and stamps a press (host PTT, VOX): what the operator did before it
// is in the counts by then, or owed
static key_order_t key_order_seen;
static unsigned queued_events, others;	// ever: the events in the queue but PTT; the looks
static int turned, queued_steps;	// knob steps the input task read, and those in the queue
static void other_task(void)
{
	if (critical != 0 || suspended != 0)
		return;
	key_order_seen = key_order_now();
	others++;
	CHECK(key_order_seen.queued == (uint16_t)queued_events && (turned == queued_steps || key_order_seen.owed));
}
void fake_critical(int step) { critical += (unsigned)step; other_task(); }
TickType_t xTaskGetTickCount(void) { return 0; }
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks) { (void)wake; (void)ticks; longjmp(scan_done, 1); }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *handle)
{
	(void)name; (void)stack; (void)arg; (void)prio; (void)handle;
	task_fn = fn;
	return pdTRUE;
}
QueueHandle_t xQueueCreate(unsigned len, unsigned size)
{
	CHECK(size == sizeof ring[0] && len <= sizeof ring / sizeof ring[0]);
	ring_len = len;
	return ring;
}
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
	(void)q;
	CHECK(wait == 0 && critical == 0);	// the task never waits for the UI
	if (ring_n == ring_len)
		return pdFALSE;
	const input_event_t *ev = item;
	memcpy(&ring[ring_n++], item, sizeof ring[0]);
	queued_events += ev->action != ACT_PTT;
	queued_steps += ev->action == ACT_ENC_STEP ? ev->value : 0;
	other_task();
	return pdTRUE;
}
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
	(void)q; (void)wait;
	if (ring_n == 0)
		return pdFALSE;
	memcpy(item, &ring[0], sizeof ring[0]);
	memmove(&ring[0], &ring[1], --ring_n * sizeof ring[0]);
	return pdTRUE;
}
void vTaskSuspendAll(void) { suspended++; }
BaseType_t xTaskResumeAll(void) { suspended--; other_task(); return pdTRUE; }
unsigned uxQueueMessagesWaiting(QueueHandle_t q) { (void)q; return ring_n; }

// --- The board and the radio core ---

enum { K_UP = 1, K_DOWN = 2, K_PTT = 4 };
static uint32_t now, keys_down;
static int8_t detents;
static uint32_t scan(void) { return keys_down; }
static int8_t encoder(void) { int8_t d = detents; detents = 0; turned += d; return d; }
static const hal_input_t input_hal = { .scan = scan, .encoder = encoder };
static const keymap_entry_t map[] = {
	{ .bit = 0, .short_action = ACT_NAV_UP, .long_action = ACT_NAV_UP },
	{ .bit = 1, .short_action = ACT_NAV_DOWN, .long_action = ACT_NAV_DOWN },
	{ .bit = 2, .short_action = ACT_PTT, .long_action = ACT_PTT, .raw_edges = true },
};
const board_t board = { .input = &input_hal, .keymap = map, .keymap_len = sizeof map / sizeof map[0] };

uint32_t hal_millis(void) { return now; }
void hal_delay_ms(uint32_t ms) { now += ms; }
void dlog(const char *fmt, ...) { (void)fmt; }
bool radio_get_zone_pos(uint16_t *zone, uint16_t *pos, uint16_t *size) { (void)zone; (void)pos; (void)size; return false; }
void radio_req_zone_pos(uint16_t pos) { (void)pos; }
bool radio_dtmf_ready(void) { return false; }
void radio_req_dtmf(char digit, bool down) { (void)digit; (void)down; }
void radio_req_tone_burst_key(bool down) { (void)down; }
void radio_req_monitor(bool down) { (void)down; }
void radio_req_monitor_held_up(void) { }

static unsigned presses;
static key_order_t at_ptt;	// what the last press carries (radio_task.c's send() reads it so)
void radio_req_ptt(bool down)
{
	if (down) {
		presses++;
		at_ptt = key_order_now();
	}
}
void radio_req_ptt_remote(bool down) { radio_req_ptt(down); }

static void scans(unsigned n)
{
	while (n--) {
		now += INPUT_SCAN_MS;
		if (setjmp(scan_done) == 0)
			task_fn(NULL);
	}
}

static void press(uint32_t key)
{
	keys_down |= key;
	scans(3);
	keys_down &= ~key;
	scans(3);
}

static unsigned ui_takes(void)
{
	input_event_t ev;
	unsigned n = 0;
	while (input_next(&ev, 0))
		n++;
	return n;
}

int main(void)
{
	input_start();
	scans(3);
	uint16_t base = input_keys_taken();
	CHECK(base == 0 && key_order_now().queued == 0);

	// PTT alone: no key before it, and its own events are not counted
	press(K_PTT);
	CHECK(presses == 1 && at_ptt.queued == 0 && at_ptt.lost == 0 && !at_ptt.owed);
	CHECK(ui_takes() == 2 && input_keys_taken() == 0);	// down and up go to the UI as well

	// Down three times, then PTT, while the UI draws: the press carries three keys the UI has not taken
	press(K_DOWN);
	press(K_DOWN);
	press(K_DOWN);
	press(K_PTT);
	CHECK(presses == 2 && at_ptt.queued == 3 && input_keys_taken() == 0);
	CHECK(ui_takes() == 5 && input_keys_taken() == at_ptt.queued);

	// A key released in the very scan PTT goes down in, below PTT in the map: its event is first, and counted
	keys_down = K_DOWN;
	scans(3);
	keys_down = K_PTT;
	scans(3);
	CHECK(presses == 3 && at_ptt.queued == 4);
	keys_down = 0;
	scans(3);
	(void)ui_takes();
	CHECK(input_keys_taken() == 4);

	// Knob steps count as one event per scan
	detents = 2;
	scans(1);
	press(K_PTT);
	CHECK(presses == 4 && at_ptt.queued == 5 && !at_ptt.owed);
	(void)ui_takes();

	// A UI stalled for more events than the queue holds: the keys lost are told apart from those on their way
	for (unsigned i = 0; i < INPUT_QUEUE_LEN + 4u; i++)
		press(i & 1u ? K_UP : K_DOWN);
	press(K_PTT);
	CHECK(presses == 5 && at_ptt.queued == 5 + INPUT_QUEUE_LEN && at_ptt.lost == 4 && !at_ptt.owed);
	CHECK(input_keys_taken() == 5);
	// Knob steps with the queue full are not lost: owed until there is room
	detents = 1;
	scans(1);
	press(K_PTT);
	CHECK(presses == 6 && at_ptt.owed && at_ptt.lost == 4 && at_ptt.queued == 5 + INPUT_QUEUE_LEN);
	CHECK(ui_takes() == INPUT_QUEUE_LEN && input_keys_taken() == 5 + INPUT_QUEUE_LEN);
	scans(1);
	press(K_PTT);
	CHECK(presses == 7 && !at_ptt.owed && at_ptt.queued == 6 + INPUT_QUEUE_LEN && at_ptt.lost == 4);
	(void)ui_takes();
	CHECK(input_keys_taken() == at_ptt.queued && critical == 0 && suspended == 0);

	// A step left over from a full queue goes out in the scan PTT goes down in: counted, not dropped in between
	for (unsigned i = 0; i < INPUT_QUEUE_LEN; i++)
		press(K_DOWN);
	uint16_t was = key_order_now().queued;
	detents = 1;
	scans(1);
	CHECK(key_order_now().owed);
	keys_down = K_PTT;
	while (presses == 7) {
		(void)ui_takes();
		scans(1);
	}
	CHECK(!at_ptt.owed && at_ptt.queued == (uint16_t)(was + 1u));
	keys_down = 0;
	scans(3);
	(void)ui_takes();
	// Turned back before there was room: nothing is owed any more
	for (unsigned i = 0; i < INPUT_QUEUE_LEN; i++)
		press(K_DOWN);
	detents = 1;
	scans(1);
	CHECK(key_order_now().owed);
	detents = -1;
	scans(1);
	CHECK(!key_order_now().owed && turned == queued_steps);
	// More steps than one event holds: the rest is owed until the next scan
	(void)ui_takes();
	detents = 100;
	scans(1);
	(void)ui_takes();
	CHECK(turned == queued_steps && others > 0);

	printf("%u checks, %u failures\n", checks, fails);
	return fails != 0;
}
