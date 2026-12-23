// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The input gesture engine (core/input/input_engine.c): press, long, repeat, raw edges, encoder, held keys
#include <stdio.h>
#include <string.h>
#include "input/input_engine.h"

static int failures;
static int checks;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

enum { K_OK, K_UP, K_PTT, K_MON, K_SIDE, K_TOP, K_5, K_STAR };

static const keymap_entry_t keymap[] = {
	{ K_OK, ACT_SELECT, ACT_QUICK, false, false, 0 },
	{ K_UP, ACT_NAV_UP, ACT_NAV_UP, false, true, 0 },
	{ K_PTT, ACT_PTT, ACT_PTT, true, false, 0 },
	{ K_MON, ACT_MONITOR, ACT_MONITOR, true, false, 0 },
	{ K_SIDE, ACT_USER_1, ACT_NONE, false, false, 0 },
	{ K_TOP, ACT_USER_3, ACT_EMERGENCY, false, false, 0 },
	{ K_5, ACT_DIGIT_5, ACT_DIGIT_5, false, false, 0 },
	{ K_STAR, ACT_QUICK, ACT_QUICK, false, false, '*' },
};

#define MAXEV 128
static input_event_t evs[MAXEV];
static int nev;
static input_engine_t e;
static uint32_t now;
static uint32_t keys;

static void emit(const input_event_t *ev, void *ctx)
{
	(void)ctx;
	if (nev < MAXEV) {
		evs[nev++] = *ev;
	}
}

static void run(uint32_t ms, int8_t enc)
{
	for (uint32_t t = 0; t < ms; t += INPUT_SCAN_MS) {
		now += INPUT_SCAN_MS;
		input_engine_step(&e, keys, enc, now, emit, NULL);
		enc = 0;
	}
}

static void reset(uint32_t held_at_start)
{
	nev = 0;
	now = 5000;
	keys = held_at_start;
	input_engine_init(&e, keymap, sizeof(keymap) / sizeof(keymap[0]), now);
	run(INPUT_SCAN_MS, 0);
}

static int count(uint8_t action, uint8_t gesture)
{
	int n = 0;
	for (int i = 0; i < nev; i++) {
		if (evs[i].action == action && evs[i].gesture == gesture) {
			n++;
		}
	}
	return n;
}

static void test_press(void)
{
	reset(0);
	keys = 1u << K_OK;
	run(200, 0);
	CHECK(nev == 0);			// nothing until release
	keys = 0;
	run(30, 0);
	CHECK(nev == 1 && evs[0].action == ACT_SELECT && evs[0].gesture == GESTURE_PRESS);
}

static void test_bounce(void)
{
	reset(0);
	keys = 1u << K_OK;			// one-sample glitch: ignored
	run(INPUT_SCAN_MS, 0);
	keys = 0;
	run(50, 0);
	CHECK(nev == 0);
}

static void test_long(void)
{
	reset(0);
	keys = 1u << K_OK;
	run(INPUT_LONG_MS - 20, 0);
	CHECK(nev == 0);
	run(40, 0);
	CHECK(nev == 1 && evs[0].action == ACT_QUICK && evs[0].gesture == GESTURE_LONG);
	run(1000, 0);
	CHECK(nev == 1);			// once, and no repeat on this key
	keys = 0;
	run(30, 0);
	CHECK(nev == 1);			// no PRESS after a LONG

	// A key with no long action: a long hold gives nothing
	reset(0);
	keys = 1u << K_SIDE;
	run(1000, 0);
	keys = 0;
	run(30, 0);
	CHECK(nev == 0);
}

// Emergency is hold to activate: its key's long action needs INPUT_HOLD_MS, not the long press time
static void test_emergency_hold(void)
{
	reset(0);
	keys = 1u << K_TOP;
	run(INPUT_HOLD_MS - 20, 0);
	CHECK(nev == 0);
	run(40, 0);
	CHECK(nev == 1 && evs[0].action == ACT_EMERGENCY && evs[0].gesture == GESTURE_LONG);
	keys = 0;
	run(30, 0);
	CHECK(nev == 1);

	// Let go between the long press time and the hold: the short action, never emergency
	reset(0);
	keys = 1u << K_TOP;
	run(INPUT_LONG_MS + 100, 0);
	keys = 0;
	run(30, 0);
	CHECK(count(ACT_EMERGENCY, GESTURE_LONG) == 0);
	CHECK(input_long_threshold(ACT_EMERGENCY, 2000) == 2000 && input_long_threshold(ACT_QUICK, 700) == 700);
}

static void test_repeat(void)
{
	reset(0);
	keys = 1u << K_UP;
	run(INPUT_LONG_MS + 20, 0);	// the debounce adds one scan
	CHECK(count(ACT_NAV_UP, GESTURE_LONG) == 1);
	CHECK(count(ACT_NAV_UP, GESTURE_REPEAT) == 0);
	run(INPUT_REPEAT_MS * 5, 0);
	int r = count(ACT_NAV_UP, GESTURE_REPEAT);
	CHECK(r >= 4 && r <= 5);
	keys = 0;
	run(30, 0);
	CHECK(count(ACT_NAV_UP, GESTURE_PRESS) == 0);
}

// Settings > Keys: a longer long press and a slower repeat (input_engine_set_timing); 0 is the defaults again
static void test_timing(void)
{
	reset(0);
	input_engine_set_timing(&e, 900, 200);
	keys = 1u << K_UP;
	run(INPUT_LONG_MS + 100, 0);
	CHECK(count(ACT_NAV_UP, GESTURE_LONG) == 0);
	run(900 - INPUT_LONG_MS, 0);
	CHECK(count(ACT_NAV_UP, GESTURE_LONG) == 1);
	run(200 * 5, 0);
	int r = count(ACT_NAV_UP, GESTURE_REPEAT);
	CHECK(r >= 4 && r <= 5);
	keys = 0;
	run(30, 0);
	reset(0);
	input_engine_set_timing(&e, 0, 0);
	keys = 1u << K_OK;
	run(INPUT_LONG_MS + 20, 0);
	CHECK(nev == 1 && evs[0].gesture == GESTURE_LONG);
}

static void test_raw_edges(void)
{
	reset(0);
	keys = 1u << K_PTT;
	run(2000, 0);
	CHECK(nev == 1 && evs[0].action == ACT_PTT && evs[0].gesture == GESTURE_DOWN);
	keys = 0;
	run(30, 0);
	CHECK(nev == 2 && evs[1].action == ACT_PTT && evs[1].gesture == GESTURE_UP);
}

static void test_chord(void)
{
	reset(0);
	keys = 1u << K_MON;
	run(50, 0);
	keys |= 1u << K_PTT;
	run(50, 0);
	keys |= 1u << K_UP;
	run(50, 0);
	keys &= ~(1u << K_UP);
	run(50, 0);
	keys = 0;
	run(50, 0);
	CHECK(count(ACT_MONITOR, GESTURE_DOWN) == 1 && count(ACT_MONITOR, GESTURE_UP) == 1);
	CHECK(count(ACT_PTT, GESTURE_DOWN) == 1 && count(ACT_PTT, GESTURE_UP) == 1);
	CHECK(count(ACT_NAV_UP, GESTURE_PRESS) == 1);
	CHECK(nev == 5);
}

static void test_held_at_start(void)
{
	reset(1u << K_PTT);			// PTT held at power-on: ignored until released
	run(1000, 0);
	CHECK(nev == 0);
	keys = 0;
	run(50, 0);
	CHECK(nev == 0);
	keys = 1u << K_PTT;
	run(50, 0);
	CHECK(nev == 1 && evs[0].gesture == GESTURE_DOWN);
}

static void test_encoder_idle(void)
{
	reset(0);
	run(1000, 0);
	CHECK(now - e.last_activity_ms >= 990);
	run(INPUT_SCAN_MS, -2);
	CHECK(nev == 1 && evs[0].action == ACT_ENC_STEP && evs[0].gesture == GESTURE_DOWN && evs[0].value == -2);
	CHECK(e.last_activity_ms == now);
	run(500, 0);
	keys = 1u << K_OK;
	run(3000, 0);
	CHECK(now - e.last_activity_ms == 0);	// holding a key counts as activity
}

// DTMF keys (radio-features.md 3.7): their edges go to the callback; a hold it takes sends no gestures
static bool dtmf_take;
static char dtmf_log[16];
static int dtmf_n;
static bool dtmf_cb(char digit, bool down, void *ctx)
{
	(void)ctx;
	if (dtmf_n < 15) {
		dtmf_log[dtmf_n++] = down ? digit : (char)(digit | 0x80);	// bit 7: an up
	}
	return dtmf_take;
}

static void test_dtmf(void)
{
	CHECK(input_dtmf_digit(&keymap[K_5]) == '5' && input_dtmf_digit(&keymap[K_STAR]) == '*');
	CHECK(input_dtmf_digit(&keymap[K_OK]) == 0 && input_dtmf_digit(&keymap[K_PTT]) == 0);
	// No callback: a digit key is a digit key
	reset(0);
	keys = 1u << K_5;
	run(100, 0);
	keys = 0;
	run(30, 0);
	CHECK(nev == 1 && evs[0].action == ACT_DIGIT_5 && evs[0].gesture == GESTURE_PRESS);
	// Taken: down and up to the callback, no PRESS, no LONG however long it is held
	reset(0);
	input_engine_set_dtmf(&e, dtmf_cb, NULL);
	dtmf_take = true;
	dtmf_n = 0;
	keys = 1u << K_5;
	run(30, 0);
	CHECK(dtmf_n == 1 && dtmf_log[0] == '5');
	run(INPUT_LONG_MS + 200, 0);
	keys = 0;
	run(30, 0);
	CHECK(nev == 0 && dtmf_n == 2 && dtmf_log[1] == (char)('5' | 0x80));
	// * with its own digit, while OK beside it keeps its gestures and never asks
	keys = (1u << K_STAR) | (1u << K_OK);
	run(100, 0);
	keys = 0;
	run(30, 0);
	CHECK(dtmf_n == 4 && dtmf_log[2] == '*' && dtmf_log[3] == (char)('*' | 0x80));
	CHECK(nev == 1 && evs[0].action == ACT_SELECT && evs[0].gesture == GESTURE_PRESS);
	// Raw-edge keys never ask
	keys = 1u << K_PTT;
	run(30, 0);
	keys = 0;
	run(30, 0);
	CHECK(dtmf_n == 4 && count(ACT_PTT, GESTURE_DOWN) == 1);
	// Refused: the key's gestures as usual, and its up isn't sent
	dtmf_take = false;
	nev = 0;
	keys = 1u << K_STAR;
	run(INPUT_LONG_MS + 100, 0);
	keys = 0;
	run(30, 0);
	CHECK(dtmf_n == 5 && dtmf_log[4] == '*' && count(ACT_QUICK, GESTURE_LONG) == 1);
	// Taken, then the callback goes away mid-hold: the hold still ends quietly
	dtmf_take = true;
	nev = 0;
	keys = 1u << K_5;
	run(30, 0);
	input_engine_set_dtmf(&e, NULL, NULL);
	run(INPUT_LONG_MS, 0);
	keys = 0;
	run(30, 0);
	CHECK(nev == 0 && dtmf_n == 6);
}

// A-D on the navigation keys (the green, up, down and red keys of a keypad radio, as a GPL multi-mode fork maps them,
// CREDITS.md): taken, a repeating key gives its digit's down and up and none of its gestures, no repeat however long
// it is held; refused, it navigates as before, its repeat included
static void test_dtmf_nav_keys(void)
{
	static const keymap_entry_t nav[] = {
		{ 0, ACT_SELECT, ACT_SELECT, false, false, 'A' },
		{ 1, ACT_NAV_UP, ACT_NAV_UP, false, true, 'B' },
		{ 2, ACT_NAV_DOWN, ACT_NAV_DOWN, false, true, 'C' },
		{ 3, ACT_BACK, ACT_BACK, false, false, 'D' },
	};
	const unsigned n = sizeof nav / sizeof nav[0];

	nev = 0;
	keys = 0;
	input_engine_init(&e, nav, n, now);
	run(INPUT_SCAN_MS, 0);
	CHECK(input_dtmf_digit(&nav[1]) == 'B' && input_dtmf_digit(&nav[3]) == 'D');
	input_engine_set_dtmf(&e, dtmf_cb, NULL);
	dtmf_take = true;
	dtmf_n = 0;
	for (unsigned i = 0; i < n; i++) {
		keys = 1u << i;
		run(INPUT_LONG_MS + INPUT_REPEAT_MS * 5, 0);
		keys = 0;
		run(30, 0);
		CHECK(dtmf_n == (int)(2 * i + 2) && dtmf_log[2 * i] == nav[i].dtmf &&
		      dtmf_log[2 * i + 1] == (char)(nav[i].dtmf | 0x80));
	}
	CHECK(nev == 0);
	// Refused (not on FM, PTT up): the keys navigate, and a held Up repeats
	dtmf_take = false;
	keys = 1u << 1;
	run(INPUT_LONG_MS + INPUT_REPEAT_MS * 5, 0);
	keys = 0;
	run(30, 0);
	CHECK(count(ACT_NAV_UP, GESTURE_REPEAT) > 0);
	nev = 0;
	keys = 1u << 3;
	run(30, 0);
	keys = 0;
	run(30, 0);
	CHECK(nev == 1 && evs[0].action == ACT_BACK && evs[0].gesture == GESTURE_PRESS);
	input_engine_set_dtmf(&e, NULL, NULL);
}

// One input task pass over injected keys: the scan runs at now, late if it waited for a shared bus
static void inj_pass(input_inj_state_t *s)
{
	input_engine_step(&e, keys | input_inj_scan(s, now), 0, now, emit, NULL);
}

// An injected PRESS (80 ms) whose scans stall behind a 150 ms LCD redraw still gives its press: it is held until the
// debounce has seen it, not only until its time. And the next one waits for scans that see it released
static void test_inject_late_scans(void)
{
	input_inj_state_t s = { .idle = INPUT_INJECT_MIN_SCANS };
	reset(0);
	CHECK(input_inj_ready(&s, now, INPUT_INJECT_GAP_MS));
	input_inj_hold(&s, 1u << K_OK, now + INPUT_INJECT_PRESS_MS);
	CHECK(!input_inj_ready(&s, now, INPUT_INJECT_GAP_MS));
	now += 150;		// the first scan after the hold started, already past its end
	inj_pass(&s);
	CHECK(s.active);	// one scan saw it: not released yet
	int passes = 0;
	while (s.active && passes < 10) {
		now += INPUT_SCAN_MS;
		inj_pass(&s);
		passes++;
	}
	CHECK(passes == INPUT_INJECT_MIN_SCANS);	// two more scans saw it held, the third released it
	CHECK(s.idle == 1);

	// Released, then the scans stall again: the gap has passed in ms, but the debounce hasn't seen the key up twice
	now = s.released_ms + 2 * INPUT_INJECT_GAP_MS;
	CHECK(!input_inj_ready(&s, now, INPUT_INJECT_GAP_MS));
	inj_pass(&s);
	CHECK(!input_inj_ready(&s, now, INPUT_INJECT_GAP_MS));
	inj_pass(&s);
	CHECK(input_inj_ready(&s, now, INPUT_INJECT_GAP_MS));
	CHECK(count(ACT_SELECT, GESTURE_PRESS) == 1);
	// The usual case: scans on time, released at its end
	input_inj_hold(&s, 1u << K_OK, now + INPUT_INJECT_PRESS_MS);
	uint32_t until = s.until;
	while (s.active) {
		now += INPUT_SCAN_MS;
		inj_pass(&s);
	}
	CHECK(s.released_ms == until);
	run(50, 0);
	CHECK(count(ACT_SELECT, GESTURE_PRESS) == 2);
}

static uint8_t ptt_edges[16];
static bool ptt_full;
static int ptt_n;
static bool ptt_send(uint8_t edge)
{
	if (ptt_full)
		return false;
	ptt_edges[ptt_n++] = edge;
	return true;
}

// The physical PTT key's edges for the radio core: a release its full queue refuses is not lost
static void test_ptt_key(void)
{
	input_ptt_key_t k = { 0 };
	input_ptt_key_step(&k, true, false, false, ptt_send);
	CHECK(ptt_n == 0);	// one scan is a bounce
	input_ptt_key_step(&k, true, false, false, ptt_send);
	CHECK(ptt_n == 1 && ptt_edges[0]);

	ptt_full = true;
	for (int i = 0; i < 5; i++)
		input_ptt_key_step(&k, false, false, false, ptt_send);
	CHECK(ptt_n == 1);
	ptt_full = false;
	input_ptt_key_step(&k, false, false, false, ptt_send);
	input_ptt_key_step(&k, false, false, false, ptt_send);
	CHECK(ptt_n == 2 && !ptt_edges[1]);	// sent, and once

	// Pressed again before the refused release could be queued (review of PR #582, blocker 2): the release still goes,
	// first, and the new press after it, so the radio never takes the two presses as one long one
	input_ptt_key_step(&k, true, false, false, ptt_send);
	input_ptt_key_step(&k, true, false, false, ptt_send);
	CHECK(ptt_n == 3 && ptt_edges[2]);
	ptt_full = true;
	input_ptt_key_step(&k, false, false, false, ptt_send);
	input_ptt_key_step(&k, false, false, false, ptt_send);
	input_ptt_key_step(&k, true, false, false, ptt_send);	// the key is down again while the queue is still full
	CHECK(ptt_n == 3);
	ptt_full = false;
	input_ptt_key_step(&k, true, false, false, ptt_send);
	CHECK(ptt_n == 4 && !ptt_edges[3]);	// the release, though the key is down
	input_ptt_key_step(&k, true, false, false, ptt_send);
	CHECK(ptt_n == 5 && ptt_edges[4]);	// then the new press
	input_ptt_key_step(&k, false, false, false, ptt_send);
	input_ptt_key_step(&k, false, false, false, ptt_send);
	CHECK(ptt_n == 6 && !ptt_edges[5]);

	// A blocked press is sent as blocked, which keys nothing and uses up a test the board armed; its release goes too
	input_ptt_key_step(&k, true, true, false, ptt_send);
	input_ptt_key_step(&k, true, true, false, ptt_send);
	CHECK(ptt_n == 7 && ptt_edges[6] == INPUT_PTT_BLOCKED);
	input_ptt_key_step(&k, false, true, false, ptt_send);
	input_ptt_key_step(&k, false, true, false, ptt_send);
	CHECK(ptt_n == 8 && ptt_edges[7] == INPUT_PTT_UP);

	// Review of 1170d2528 (PR #602), finding 4: a short second press made while the release is owed. The radio never
	// saw it, so once the release went it goes as blocked, with its release: the radio keys nothing for it and uses
	// up a test armed for that press. First with the queue full through the whole press
	#define PTT_SCAN(down) input_ptt_key_step(&k, (down), false, false, ptt_send)
	ptt_n = 0;
	PTT_SCAN(true);
	PTT_SCAN(true);
	CHECK(ptt_n == 1 && ptt_edges[0] == INPUT_PTT_DOWN);
	ptt_full = true;
	PTT_SCAN(false);
	PTT_SCAN(false);
	PTT_SCAN(true);
	PTT_SCAN(true);		// the second press, debounced while the release is owed
	PTT_SCAN(false);
	PTT_SCAN(false);	// and over
	CHECK(ptt_n == 1);
	ptt_full = false;
	PTT_SCAN(false);
	CHECK(ptt_n == 2 && ptt_edges[1] == INPUT_PTT_UP);
	PTT_SCAN(false);
	CHECK(ptt_n == 4 && ptt_edges[2] == INPUT_PTT_BLOCKED && ptt_edges[3] == INPUT_PTT_UP);
	PTT_SCAN(false);
	CHECK(ptt_n == 4);
	// Then the release queued on the very scan the second press is debounced, the press over two scans later
	ptt_n = 0;
	PTT_SCAN(true);
	PTT_SCAN(true);
	ptt_full = true;
	PTT_SCAN(false);
	PTT_SCAN(false);
	PTT_SCAN(true);
	ptt_full = false;
	PTT_SCAN(true);		// debounced, and the release goes
	CHECK(ptt_n == 2 && ptt_edges[0] == INPUT_PTT_DOWN && ptt_edges[1] == INPUT_PTT_UP);
	PTT_SCAN(false);
	PTT_SCAN(false);
	CHECK(ptt_n == 4 && ptt_edges[2] == INPUT_PTT_BLOCKED && ptt_edges[3] == INPUT_PTT_UP);
	// A blocked press the queue loses too is not offered again: its sender dropped the test (radio_sm_post_ptt)
	ptt_n = 0;
	PTT_SCAN(true);
	PTT_SCAN(true);
	ptt_full = true;
	PTT_SCAN(false);
	PTT_SCAN(false);
	PTT_SCAN(true);
	PTT_SCAN(true);
	PTT_SCAN(false);
	PTT_SCAN(false);
	ptt_full = false;
	PTT_SCAN(false);	// the release
	ptt_full = true;
	PTT_SCAN(false);	// the blocked press, lost
	ptt_full = false;
	PTT_SCAN(false);
	PTT_SCAN(false);
	CHECK(ptt_n == 2 && !k.held && !k.release && !k.missed);
	#undef PTT_SCAN
}

static int merged_downs;
static void merged_emit(const input_event_t *ev, void *ctx)
{
	(void)ctx;
	if (ev->action == ACT_PTT && ev->gesture == GESTURE_DOWN)
		merged_downs++;
}

// PR #599 re-review, finding 1: an injected hold keeps the merged key down, so the user's press over it makes no
// merged edge. The key's own edge says so (alone), and the radio takes it as the press
static void test_ptt_key_alone(void)
{
	static const keymap_entry_t map[] = { { .bit = 3, .short_action = ACT_PTT, .raw_edges = true } };
	input_engine_t eng;
	input_ptt_key_t k = { 0 };
	uint32_t t = 0, ptt = 1u << 3;
	input_engine_init(&eng, map, 1, t);
	ptt_n = 0;
	merged_downs = 0;
	// one scan as input_task.c runs it: the key's own edge, then the engine on the merged keys
	#define SCAN(phys, inj) do { \
		input_ptt_key_step(&k, (phys) != 0, false, input_engine_held(&eng, ptt), ptt_send); \
		input_engine_step(&eng, (phys) | (inj), 0, t += INPUT_SCAN_MS, merged_emit, NULL); \
	} while (0)
	SCAN(0u, 0u);
	SCAN(0u, ptt);
	SCAN(0u, ptt);	// the injected down edge (refused by the radio on a busy channel)
	CHECK(merged_downs == 1 && ptt_n == 0);
	SCAN(ptt, ptt);
	SCAN(ptt, ptt);	// the user's press over the hold
	CHECK(merged_downs == 1 && ptt_n == 1 && ptt_edges[0] == INPUT_PTT_ALONE);
	SCAN(0u, ptt);
	SCAN(0u, ptt);
	CHECK(ptt_n == 2 && ptt_edges[1] == INPUT_PTT_UP);
	// The hold released, a press makes both edges again: the key's own first, then the merged one
	SCAN(0u, 0u);
	SCAN(0u, 0u);
	SCAN(ptt, 0u);
	SCAN(ptt, 0u);
	CHECK(merged_downs == 2 && ptt_n == 3 && ptt_edges[2] == INPUT_PTT_DOWN);
	#undef SCAN
}

int main(void)
{
	test_press();
	test_bounce();
	test_long();
	test_emergency_hold();
	test_repeat();
	test_timing();
	test_raw_edges();
	test_chord();
	test_held_at_start();
	test_encoder_idle();
	test_dtmf();
	test_dtmf_nav_keys();
	test_inject_late_scans();
	test_ptt_key();
	test_ptt_key_alone();
	printf("# inputTest: %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
