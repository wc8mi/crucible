// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The calibration menu's screen state for the radio core's tests (radio_sm.h radio_pa_menu_want_t), kept as
// radio_task.c keeps it: each call writes the whole state, and the radio core reads it at its next request, poll or
// tick. test_pa_wake sends the request radio_task.c queues after a write; leaving it out is a lost request
#ifndef TEST_PA_MENU_WANT_H
#define TEST_PA_MENU_WANT_H
#if CONFIG_PA_LEVEL_MENU
#include <string.h>
#include "radio/radio_sm.h"

static radio_pa_menu_want_t test_pa_want;
static uint8_t test_pa_sessions;
static uint32_t test_pa_arms;
static uint16_t test_pa_staged[RADIO_PA_MENU_LEVELS];

static bool test_pa_read(radio_pa_menu_want_t *w)
{
	*w = test_pa_want;
	return w->session != 0u;
}

// The state for sm, fresh the first time sm (just started) reads it
static void test_pa_source(radio_sm_t *sm)
{
	if (sm->pa_menu_read != test_pa_read) {
		memset(&test_pa_want, 0, sizeof test_pa_want);
		memset(test_pa_staged, 0, sizeof test_pa_staged);
		radio_sm_pa_menu_source(sm, test_pa_read);
	}
}

// radio_task.c's write (radio_pa_menu_put): a level write sends the levels test_pa_stage staged, a hold or close none
static void test_pa_write(radio_sm_t *sm, bool open, bool hold, uint32_t hz, uint8_t level, uint16_t drive)
{
	test_pa_source(sm);
	if (!open || hold)
		memset(test_pa_staged, 0, sizeof test_pa_staged);
	radio_pa_menu_put(&test_pa_want, &test_pa_sessions, &test_pa_arms, open, hold, hz, level, drive,
			  open && !hold ? test_pa_staged : NULL);
}

// The levels the screen has staged, sent with the next level write (radio_req_pa_menu_level's staged)
static inline void test_pa_stage(radio_sm_t *sm, const uint16_t staged[RADIO_PA_MENU_LEVELS])
{
	test_pa_source(sm);
	memcpy(test_pa_staged, staged, sizeof test_pa_staged);
}

// The radio's own PTT, read now (radio_req_ptt_key): the press names the test on the screen
static inline radio_req_t test_pa_key(bool down)
{
	return (radio_req_t){ .type = RREQ_PTT, .arg = down ? RADIO_PTT_KEY : RADIO_PTT_UP,
			      .arg2 = down ? test_pa_want.arm : 0u };
}

static void test_pa_wake(radio_sm_t *sm, uint32_t now_ms)
{
	const radio_req_t r = { .type = RREQ_PA_MENU, .arg = RADIO_PA_MENU_REQ_WAKE };
	radio_sm_request(sm, &r, now_ms);
}
#endif
#endif
