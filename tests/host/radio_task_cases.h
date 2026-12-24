// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// radioTaskTest: the real radio_task.c and input_task.c, their queues and loops, over this test's fake radio
// (stubs/radio_rtos stands in for FreeRTOS). Included by radioCoreTest.c. The PTT edges come in as they do on the radio:
// the keys and the injected ones through the input task's scan, rigctld through radio_req_ptt (netSvcCases.c has its T
// command), a network client through radio_req_ptt_host
#include <setjmp.h>
#include "FreeRTOS.h"
#include "input/input.h"
#include "radio/radio.h"

static void (*task_fn)(void *);		// the radio task
static void (*input_fn)(void *);	// the input task
#define TASK_SCAN_MS	10u		// INPUT_SCAN_MS (input_engine.h, whose now parameters shadow this test's)
static jmp_buf task_out, input_out;
static uint32_t task_until;
static radio_req_t task_q[16];
static int task_queued;
static int task_locks;
static input_event_t event_q[16];	// the UI's events: nobody reads them here
static uint32_t task_keys;		// the physical keys down now, by their bits in task_keymap

enum { BIT_PTT = 1, BIT_BURST = 2 };
static const keymap_entry_t task_keymap[] = {
	{ BIT_PTT, ACT_PTT, ACT_PTT, true, false, 0 },
	{ BIT_BURST, ACT_TONE_BURST, ACT_TONE_BURST, true, false, 0 },
};
static uint32_t task_scan_keys(void) { return task_keys; }
static const hal_input_t task_input = { .scan = task_scan_keys };

QueueHandle_t xQueueCreate(unsigned len, unsigned size)
{
	if (size == sizeof event_q[0]) {
		CHECK(len == sizeof event_q / sizeof event_q[0]);
		return event_q;
	}
	CHECK(len == sizeof task_q / sizeof task_q[0] && size == sizeof task_q[0]);
	return task_q;
}

BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
	(void)wait;
	if (q == event_q)
		return pdTRUE;
	CHECK(q == task_q);
	if (task_queued == (int)(sizeof task_q / sizeof task_q[0]))
		return pdFALSE;
	memcpy(&task_q[task_queued++], item, sizeof task_q[0]);
	return pdTRUE;
}

unsigned uxQueueMessagesWaiting(QueueHandle_t q) { CHECK(q == event_q); return 0; }

// One pass of the input task, which waits once in its loop, after its scan
static void input_scan(void)
{
	if (setjmp(input_out) == 0)
		input_fn(NULL);
}
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks)
{
	(void)wake;
	CHECK(ticks == TASK_SCAN_MS);
	longjmp(input_out, 1);
}

// Nothing queued: the wait passes, with a key scan when one is due, and the task is left once the test's time is up
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait)
{
	CHECK(q == task_q);
	if (task_queued != 0) {
		memcpy(item, &task_q[0], sizeof task_q[0]);
		memmove(&task_q[0], &task_q[1], (size_t)--task_queued * sizeof task_q[0]);
		return pdTRUE;
	}
	if (wait == 0u)
		return pdFALSE;
	if ((int32_t)(task_until - now) <= 0)
		longjmp(task_out, 1);
	if (++now % TASK_SCAN_MS == 0u)
		input_scan();
	return pdFALSE;
}

void dlog(const char *fmt, ...) { (void)fmt; }

SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &task_locks; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
	(void)wait;
	CHECK(s == &task_locks);
	task_locks++;
	return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
	CHECK(s == &task_locks);
	task_locks--;
	return pdTRUE;
}
TickType_t xTaskGetTickCount(void) { return now; }
void vTaskSuspendAll(void) { }
BaseType_t xTaskResumeAll(void) { return pdTRUE; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *t)
{
	(void)stack; (void)arg; (void)prio; (void)t;
	if (strcmp(name, "input") == 0)
		input_fn = fn;
	else
		task_fn = fn;
	return pdTRUE;
}

void task_radio_get_view(radio_view_t *v);	// the task's own (radio_task_wrap.c)

// Both tasks for this long
static void task_run(uint32_t ms)
{
	task_until = now + ms;
	if (setjmp(task_out) == 0)
		task_fn(NULL);
	CHECK(task_locks == 0 && task_queued == 0);
}

input_inject_t task_input_inject_ptt(bool down, uint32_t max_ms);	// the task's own (input_task_wrap.c)
void task_radio_req_tone_burst(bool on, uint32_t max_ms);

static void task_key(uint8_t bit, bool down)
{
	task_keys = down ? task_keys | 1u << bit : task_keys & ~(1u << bit);
}

// Every way to start a transmission: the first three are radioCoreTest.c's
enum { TASK_INJECTED = PTT_SOURCES, TASK_RAW_INJECTED, TASK_BURST_KEY, TASK_BURST_LINK, TASK_SOURCES };
static const char *const task_names[TASK_SOURCES] = {
	"key", "rigctld", "network", "injected (debug link, web)", "injected key bits", "tone burst key",
	"tone burst (debug link)",
};

static void task_check(bool ok, const char *where, int from)
{
	CHECK(ok);
	if (!ok)
		printf("  %s, from %s\n", where, task_names[from]);
}

static void task_ptt(int from, bool down)
{
	switch (from) {
	case PTT_KEY: task_key(BIT_PTT, down); break;
	case PTT_RIGCTLD: radio_req_ptt(down); break;
	case PTT_NETWORK: radio_req_ptt_host(down); break;
	case TASK_INJECTED: CHECK(task_input_inject_ptt(down, 4000) == INPUT_INJ_OK); break;
	case TASK_RAW_INJECTED:
		if (down)
			CHECK(input_inject_keys(1u << BIT_PTT, 5000) == INPUT_INJ_OK);
		else
			input_inject_release(1u << BIT_PTT);
		break;
	case TASK_BURST_KEY: task_key(BIT_BURST, down); break;
	default: task_radio_req_tone_burst(down, 5000); break;
	}
}

static uint8_t task_menu(void)
{
	radio_view_t v;
	task_radio_get_view(&v);
	return v.pa_menu;
}

static bool task_idle(void)
{
	radio_view_t v;
	task_radio_get_view(&v);
	return !hw.keyed && v.state != RS_TX;
}

static void task_channel_keys(int from, uint32_t uhf)
{
	task_ptt(from, true);
	task_run(60);
	task_check(hw.keyed && hw.tx_hz == uhf, "the channel", from);
	task_ptt(from, false);
	task_run(1000);		// a tone burst lasts its shortest time
	task_check(task_idle(), "the channel's release", from);
}

static void task_menu_open(uint32_t slot, uint16_t drive)
{
	radio_req_pa_menu_hold(slot);
	radio_req_pa_menu_level(0, drive, NULL);
	task_run(60);
	CHECK(task_menu() == RADIO_PA_MENU_OPEN);
}

// While the menu is open only the radio's own PTT keys, and only with a level on the screen. Nothing else does, and
// nothing it tried is left for later: once the menu is closed and the source has let go, its next press is the channel's
static void test_radio_task_pa_menu(void)
{
	const uint32_t uhf = 446000000u, slot = 446500000u;

	for (int from = 0; from < TASK_SOURCES; from++) {
		task_channel_keys(from, uhf);
		for (int adjust = 0; adjust < 2; adjust++) {
			task_menu_open(slot, adjust ? 650 : 0);
			int calls = hw.tx_calls;
			task_ptt(from, true);
			task_run(500);
			if (adjust && from == PTT_KEY)
				task_check(hw.keyed && hw.tx_hz == slot && fake_trial_drive == 650 &&
					   task_menu() == RADIO_PA_MENU_KEYED, "the test", from);
			else
				task_check(task_idle() && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_OPEN,
					   adjust ? "a level on the screen" : "no level on the screen", from);
			task_ptt(from, false);
			task_run(100);
			task_check(task_idle() && task_menu() == RADIO_PA_MENU_OPEN, "released", from);
			radio_req_pa_menu_close();
			task_run(60);
			CHECK(task_menu() == RADIO_PA_MENU_OFF);
			task_channel_keys(from, uhf);
		}

		// Another source's press during a test doesn't move it
		if (from == PTT_KEY)
			continue;
		task_menu_open(slot, 650);
		task_key(BIT_PTT, true);
		task_run(60);
		int calls = hw.tx_calls;
		task_ptt(from, true);
		task_run(100);
		task_check(hw.keyed && hw.tx_hz == slot && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_KEYED,
			   "a press during the test", from);
		task_ptt(from, false);
		task_key(BIT_PTT, false);
		task_run(100);
		task_check(task_idle() && task_menu() == RADIO_PA_MENU_OPEN, "the test's end", from);
		radio_req_pa_menu_close();
		task_run(60);
	}

	// An injected PTT held from before the menu opened ends there, and no test starts from it
	CHECK(task_input_inject_ptt(true, 4000) == INPUT_INJ_OK);
	int calls = hw.tx_calls;
	task_menu_open(slot, 650);
	task_run(200);
	CHECK(task_idle() && hw.tx_calls == calls);
	radio_req_pa_menu_close();
	task_run(200);
	CHECK(task_idle() && hw.tx_calls == calls);

	// The UI task hangs during a test: PTT's release still ends it, and so does the menu's close with PTT down
	task_menu_open(slot, 650);
	task_key(BIT_PTT, true);
	task_run(500);
	CHECK(hw.keyed);
	task_key(BIT_PTT, false);
	task_run(100);
	CHECK(task_idle() && task_menu() == RADIO_PA_MENU_OPEN);
	task_key(BIT_PTT, true);
	task_run(100);
	CHECK(hw.keyed);
	calls = hw.tx_calls;
	radio_req_pa_menu_close();
	task_run(300);
	CHECK(task_idle() && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_OFF);
	task_key(BIT_PTT, false);
	task_run(60);
	task_channel_keys(PTT_KEY, uhf);
}

// The physical key read on Levels and handled once Adjust has its drive: the press is the scan's, not the queue's
static void test_radio_task_queued_press(void)
{
	const uint32_t uhf = 446000000u, slot = 446500000u, moved = 441250000u;
	task_menu_open(slot, 0);
	int calls = hw.tx_calls;
	task_key(BIT_PTT, true);
	for (int scan = 0; scan < 20 && task_queued == 0; scan++)
		input_scan();	// the radio task doesn't run: the press waits in its queue
	CHECK(task_queued == 1);
	radio_req_pa_menu_level(0, 650, NULL);
	task_run(300);
	CHECK(task_idle() && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_OPEN);
	task_key(BIT_PTT, false);
	task_run(100);
	task_key(BIT_PTT, true);
	task_run(100);
	CHECK(hw.keyed && hw.tx_hz == slot && fake_trial_drive == 650 && task_menu() == RADIO_PA_MENU_KEYED);
	task_key(BIT_PTT, false);
	task_run(100);

	// The first scan of a press on Levels, the second, which ends its debounce, once Adjust has its drive
	radio_req_pa_menu_hold(slot);
	task_run(60);
	calls = hw.tx_calls;
	task_key(BIT_PTT, true);
	input_scan();
	CHECK(task_queued == 0);
	radio_req_pa_menu_level(0, 650, NULL);
	input_scan();
	CHECK(task_queued >= 1);
	task_run(300);
	CHECK(task_idle() && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_OPEN);
	task_key(BIT_PTT, false);
	task_run(100);

	// A key down for one scan on Levels is no press: the next one names the test on the screen then
	radio_req_pa_menu_hold(slot);
	task_run(60);
	task_key(BIT_PTT, true);
	input_scan();
	task_key(BIT_PTT, false);
	input_scan();
	radio_req_pa_menu_level(0, 650, NULL);
	task_key(BIT_PTT, true);
	task_run(100);
	CHECK(hw.keyed && hw.tx_hz == slot && fake_trial_drive == 650 && task_menu() == RADIO_PA_MENU_KEYED);
	task_key(BIT_PTT, false);
	task_run(100);

	// And one read on one Adjust page doesn't key the next one's drive
	calls = hw.tx_calls;
	task_key(BIT_PTT, true);
	input_scan();
	radio_req_pa_menu_hold(slot);
	radio_req_pa_menu_level(1, 700, NULL);
	task_run(300);
	CHECK(task_idle() && hw.tx_calls == calls);
	task_key(BIT_PTT, false);
	task_run(100);

	// A codeplug written meanwhile, then the close and a press in one go
	chans[1].rx_hz = chans[1].tx_hz = moved;
	cp_serial++;
	task_run(100);
	CHECK(task_idle() && hw.rx_hz == slot);
	radio_req_pa_menu_close();
	radio_req_ptt_key(true);
	task_run(60);
	CHECK(hw.keyed && hw.tx_hz == moved);
	radio_req_ptt_key(false);
	task_run(100);
	chans[1].rx_hz = chans[1].tx_hz = uhf;
	cp_serial++;
	task_run(100);
	task_channel_keys(PTT_KEY, uhf);
}

// Power-off closes the calibration menu: nothing keys the channel from then on, and the shutdown goes through. Canceled
// (the knob holds the supply), the channel keys again
static void test_radio_task_menu_power_off(void)
{
	const uint32_t uhf = 446000000u, slot = 446500000u;
	for (int keyed = 0; keyed < 2; keyed++) {
		task_menu_open(slot, 650);
		task_key(BIT_PTT, keyed != 0);
		task_run(100);
		CHECK(hw.keyed == (keyed != 0));
		int calls = hw.tx_calls;
		if (!keyed) {	// as the menu's leave() and the app's power_off() do
			radio_req_pa_menu_hold(0);
			radio_req_ptt(false);
		}
		radio_req_power_off();
		task_radio_req_tone_burst(true, 5000);
		task_run(200);
		CHECK(!hw.keyed && hw.tx_calls == calls && task_menu() == RADIO_PA_MENU_OFF);
		task_radio_req_tone_burst(false, 0);
		radio_req_ptt(true);
		task_run(200);
		CHECK(!hw.keyed && hw.tx_calls == calls);
		radio_req_ptt(false);
		task_key(BIT_PTT, false);
		task_run(1000);
		CHECK(!radio_power_off_busy() && !hw.keyed && hw.tx_calls == calls);	// app.c may cut the supply
		task_key(BIT_PTT, true);
		task_run(200);
		CHECK(!hw.keyed && hw.tx_calls == calls);
		task_key(BIT_PTT, false);
		task_run(100);
		radio_req_power_off_cancel();
		radio_req_pa_menu_close();
		task_run(1000);
		task_channel_keys(PTT_KEY, uhf);
	}
}

static void test_radio_task(void)
{
	const keymap_entry_t *map = board.keymap;
	uint8_t len = board.keymap_len;
	const hal_input_t *in = board.input;
	board.keymap = task_keymap;
	board.keymap_len = sizeof task_keymap / sizeof task_keymap[0];
	board.input = &task_input;
	pa_menu_ptt_setup(446000000u);
	radio_core_start();
	input_start();
	task_run(60);
	test_radio_task_pa_menu();
	test_radio_task_queued_press();
	test_radio_task_menu_power_off();
	pa_menu_ptt_teardown();
	board.keymap = map;
	board.keymap_len = len;
	board.input = in;
}
