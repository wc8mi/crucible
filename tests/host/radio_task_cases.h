// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// radioTaskTest: the real radio_task.c, its queue and its loop, over this test's fake radio (stubs/radio_rtos stands in
// for FreeRTOS). Included by radioCoreTest.c. The PTT edges come in as they do on the radio: the key through
// input_forward, rigctld through radio_req_ptt (netSvcCases.c has its T command), a network client through
// radio_req_ptt_host
#include <setjmp.h>
#include "FreeRTOS.h"
#include "input/input_forward.h"
#include "radio/radio.h"

static void (*task_fn)(void *);
static jmp_buf task_out;
static uint32_t task_until;
static radio_req_t task_q[16];
static int task_queued;
static int task_locks;
static bool task_ok;	// the physical OK key

QueueHandle_t xQueueCreate(unsigned len, unsigned size)
{
	CHECK(len == sizeof task_q / sizeof task_q[0] && size == sizeof task_q[0]);
	return task_q;
}

BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait)
{
	(void)wait;
	CHECK(q == task_q);
	if (task_queued == (int)(sizeof task_q / sizeof task_q[0]))
		return pdFALSE;
	memcpy(&task_q[task_queued++], item, sizeof task_q[0]);
	return pdTRUE;
}

// Nothing queued: the wait passes, and the task is left once the test's time is up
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
	now++;
	return pdFALSE;
}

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
	(void)name; (void)stack; (void)arg; (void)prio; (void)t;
	task_fn = fn;
	return pdTRUE;
}
bool input_key_down(uint8_t action) { return action == ACT_SELECT && task_ok; }

void task_radio_get_view(radio_view_t *v);	// the task's own (radio_task_wrap.c)

// The radio task for this long
static void task_run(uint32_t ms)
{
	task_until = now + ms;
	if (setjmp(task_out) == 0)
		task_fn(NULL);
	CHECK(task_locks == 0 && task_queued == 0);
}

static void task_ptt(int from, bool down)
{
	const input_event_t ev = { .action = ACT_PTT, .gesture = down ? GESTURE_DOWN : GESTURE_UP };
	if (from == PTT_KEY)
		input_forward(&ev, false);
	else if (from == PTT_RIGCTLD)
		radio_req_ptt(down);
	else
		radio_req_ptt_host(down);
}

static uint8_t task_menu(void)
{
	radio_view_t v;
	task_radio_get_view(&v);
	return v.pa_menu;
}

static void task_channel_keys(int from, uint32_t uhf)
{
	task_ptt(from, true);
	task_run(50);
	ptt_check(hw.keyed && hw.tx_hz == uhf, "the channel", from);
	task_ptt(from, false);
	task_run(50);
	ptt_check(!hw.keyed, "the channel's release", from);
}

static void test_radio_task_pa_menu(void)
{
	const uint32_t uhf = 446000000u, slot = 446500000u;
	pa_menu_ptt_setup(uhf);
	radio_core_start();
	task_run(50);

	for (int from = 0; from < PTT_SOURCES; from++) {
		task_channel_keys(from, uhf);

		// Open: no press is queued, and none keys anything
		radio_req_pa_menu_hold(slot);
		radio_req_pa_menu_level(0, 650, NULL);
		task_run(50);
		CHECK(task_menu() == RADIO_PA_MENU_OPEN);
		task_ptt(from, true);
		ptt_check(task_queued == 0, "refused at the sender", from);
		task_run(500);
		ptt_check(!hw.keyed && task_menu() == RADIO_PA_MENU_OPEN, "open", from);
		task_ptt(from, false);
		task_run(50);

		// A test through the mailbox, which PTT neither ends nor holds
		task_ok = true;
		radio_req_pa_menu_test(true);
		task_run(50);
		ptt_check(hw.keyed && hw.tx_hz == slot && fake_trial_drive == 650 && task_menu() == RADIO_PA_MENU_KEYED,
			  "the test", from);
		task_ptt(from, true);
		task_run(50);
		task_ptt(from, false);
		task_run(50);
		ptt_check(hw.keyed && task_menu() == RADIO_PA_MENU_KEYED, "PTT during the test", from);
		task_ok = false;
		radio_req_pa_menu_test(false);
		task_run(50);
		ptt_check(!hw.keyed && task_menu() == RADIO_PA_MENU_OPEN, "the test's end", from);

		// Closed: the next press is the channel's
		radio_req_pa_menu_close();
		task_channel_keys(from, uhf);
		CHECK(task_menu() == RADIO_PA_MENU_OFF);
	}

	// The UI task hangs with OK down: the key's release ends the test without it, and a key that is up starts none
	radio_req_pa_menu_hold(slot);
	radio_req_pa_menu_level(0, 650, NULL);
	task_ok = true;
	radio_req_pa_menu_test(true);
	task_run(500);
	CHECK(hw.keyed);
	task_ok = false;
	task_run(100);
	CHECK(!hw.keyed && task_menu() == RADIO_PA_MENU_OPEN);
	int calls = hw.tx_calls;
	radio_req_pa_menu_test(true);
	task_run(100);
	CHECK(!hw.keyed && hw.tx_calls == calls);
	radio_req_pa_menu_close();
	task_channel_keys(PTT_KEY, uhf);
	pa_menu_ptt_teardown();
}
