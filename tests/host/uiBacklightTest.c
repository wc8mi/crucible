// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host unit tests for core/ui/ui_backlight.c + core/input/input_engine.c
// (Display toggle early screen timeout, dark-wake rules, and PR #532 review regressions A/B/C)
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "input/input_engine.h"
#include "radio/battery.h"
#include "ui/ui_backlight.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

typedef struct {
	input_event_t ev[16];
	uint8_t head;
	uint8_t tail;
} ev_queue_t;

static void q_emit(const input_event_t *ev, void *ctx)
{
	ev_queue_t *q = ctx;
	if (q->tail < 16)
		q->ev[q->tail++] = *ev;
}

static bool q_pending(const ev_queue_t *q)
{
	return q->head < q->tail;
}

static bool q_pop(ev_queue_t *q, input_event_t *out)
{
	if (!q_pending(q))
		return false;
	*out = q->ev[q->head++];
	return true;
}

static void engine_press(input_engine_t *e, ev_queue_t *q, uint32_t mask, uint32_t t_ms)
{
	// Two scans establish debounce (raw_prev == raw)
	input_engine_step(e, mask, 0, t_ms, q_emit, q);
	input_engine_step(e, mask, 0, t_ms + 10, q_emit, q);
}

static ui_backlight_in_t base_in(uint32_t now_ms, uint32_t idle_ms, uint32_t seq)
{
	return (ui_backlight_in_t){
		.now_ms = now_ms,
		.idle_ms = idle_ms,
		.activity_seq = seq,
		.brightness = 100,
		.dim_s = 10,
		.off_s = 40,
		.batt_level = BATT_OK,
		.test_hold = -1,
	};
}

// 1. Lit screen -> Display toggle darkens immediately (screen and keypad light off)
static void test_lit_darkens_and_wakes_without_action(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(batt_key_light(bl.pct, 100));

	// Tap Display toggle while lit: delivered to ui_app_key, which raises sleep_req
	CHECK(ui_backlight_on_key(&bl, false, false, false, false, false));
	in = base_in(1100, 0, 2);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	CHECK(!batt_key_light(bl.pct, 100));

	// Stays dark while idle and no wake source arrives
	in = base_in(5000, 3900, 2);
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Fast tap while dark (event arrives before a tick wakes the screen):
	// wake tap is swallowed (does NOT run Display toggle or any command), screen wakes at normal brightness
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false, false));
	in = base_in(5100, 0, 3);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(batt_key_light(bl.pct, 100));

	// Normal timeout restarts from wake tap: dims after 10 s, off after 40 s
	in = base_in(15099, 9999, 3);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	in = base_in(15100, 10000, 3);
	CHECK(ui_backlight_step(&bl, &in) == 20);
	in = base_in(45100, 40000, 3);
	CHECK(ui_backlight_step(&bl, &in) == 0);
}

// 2. Slow tap while dark: physical key-down wakes backlight on a UI tick BEFORE release arrives;
//    release event MUST still be swallowed so Display toggle's release does NOT darken the screen again
static void test_dark_wake_slow_tap_release_swallowed(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Darken via Display toggle
	in = base_in(1100, 0, 2);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// User presses Display toggle key DOWN at t=5000 (activity_seq advances 2 -> 3, any_key_held = true)
	// UI tick runs at t=5050 BEFORE key release: screen wakes, wake_swallow latches
	in = base_in(5050, 50, 3);
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(bl.wake_swallow);

	// User releases key at t=5120 -> PRESS event arrives (any_key_held = false): MUST be swallowed!
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false, false));
	CHECK(!bl.wake_swallow);
	in = base_in(5120, 0, 3);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Subsequent tap on the now-lit screen IS delivered normally
	CHECK(ui_backlight_on_key(&bl, false, false, false, false, false));
	in = base_in(6000, 0, 4);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
}

// 3. Long-press Display toggle on lit screen: holding the key after LONG fires and releasing it must NOT wake it back up
static void test_long_press_display_toggle_stays_dark_on_release(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Key down at seq=2, LONG fires while key is still held down
	in = base_in(1600, 0, 2);
	in.any_key_held = true;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Finger still held at 1650 ms (seq unchanged = 2) -> stays dark
	in = base_in(1650, 0, 2);
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Finger lifts at 1700 ms (seq unchanged = 2) -> stays dark
	in = base_in(1700, 0, 2);
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// New key press later (seq = 3) wakes normally
	in = base_in(3000, 0, 3);
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

// 4. Dim screen, Never (off_s = 0, dim_s = 0), and /dim (off_s = 0, dim_s > 0)
static void test_dim_never_and_dim_only_settings(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);

	// Backlight Dim/Off = Never (0, 0): Display toggle still darkens at once
	ui_backlight_in_t in = base_in(1000, 0, 1);
	in.dim_s = 0;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	in = base_in(2000, 0, 2);
	in.dim_s = 0;
	in.off_s = 0;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	// Stays dark indefinitely until a wake source arrives
	in = base_in(120000, 118000, 2);
	in.dim_s = 0;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	// Wake on key: stays lit indefinitely on Never (no persistent screen-off state)
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false, false));
	in = base_in(120100, 0, 3);
	in.dim_s = 0;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	in = base_in(240000, 119900, 3);
	in.dim_s = 0;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Backlight Dim/Off = 10s/dim (dim_s = 10, off_s = 0): dims after 10 s, never auto-offs;
	// Display toggle while dim darkens at once
	in = base_in(255000, 15000, 3);
	in.dim_s = 10;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 20);
	CHECK(ui_backlight_on_key(&bl, false, false, false, false, false));	// dim is NOT dark: event is delivered
	in = base_in(255100, 0, 4);
	in.dim_s = 10;
	in.off_s = 0;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(300000, 44900, 4);
	in.dim_s = 10;
	in.off_s = 0;
	CHECK(ui_backlight_step(&bl, &in) == 0);
}

// 5. Held-on states (view_holds: playing call/open squelch/TX/sat pass; ui_holds: RSSI graph) keep screen lit
static void test_held_on_stays_lit_and_wakes_from_dark(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Active call / open squelch / TX / sat pass: Display toggle does NOT darken
	in = base_in(2000, 0, 2);
	in.view_holds = true;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	// When the call ends, normal timeout applies (no delayed/persistent sleep from earlier tap)
	in = base_in(3000, 1000, 2);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// RSSI graph open (ui_holds): Display toggle does NOT darken
	in = base_in(4000, 0, 3);
	in.ui_holds = true;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Darken while idle, then incoming call (view_holds) wakes at normal brightness
	in = base_in(5000, 0, 4);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(8000, 3000, 4);
	in.view_holds = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	// After call ends at t=9000, stays lit for normal timeout from radio_active_ms (8000)
	in = base_in(15000, 10000, 4);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Darken again, then UI alert/banner (ui_wake) wakes at normal brightness
	in = base_in(16000, 0, 5);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(20000, 4000, 5);
	in.ui_wake = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

// 6. Live keys (PTT, Monitor, Emergency) still act while waking a dark screen
static void test_live_keys_act_while_dark(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	in = base_in(1100, 0, 2);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// act_while_dark = true -> delivered immediately AND clears early_sleep
	CHECK(ui_backlight_on_key(&bl, true, false, false, true, false));
	in = base_in(2000, 0, 3);
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

// 7. Regression A (PR #532 Codex Spec): wake tap releases and queues Display toggle AFTER input_next times out
//    and BEFORE ui_backlight_step() samples input (any_key_held == false, queue_pending == true).
//    The queued Display toggle action MUST be swallowed so the screen wakes and stays lit.
static void test_regression_a_queued_display_toggle_after_timeout(void)
{
	static const keymap_entry_t km[] = {
		{ .bit = 0, .short_action = ACT_DISPLAY_TOGGLE, .long_action = ACT_NONE, .raw_edges = false },
	};
	input_engine_t eng;
	ev_queue_t q;
	ui_backlight_t bl;
	memset(&q, 0, sizeof q);
	input_engine_init(&eng, km, 1, 1000);
	engine_press(&eng, &q, 0, 1000);
	ui_backlight_init(&bl, 1000);

	ui_backlight_in_t in = base_in(1020, 1020 - eng.last_activity_ms, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// First tap while lit: press & release -> ACT_DISPLAY_TOGGLE PRESS darkens screen
	engine_press(&eng, &q, 1u, 1100);
	engine_press(&eng, &q, 0u, 1160);
	input_event_t ev;
	CHECK(q_pop(&q, &ev) && ev.action == ACT_DISPLAY_TOGGLE && ev.gesture == GESTURE_PRESS);
	CHECK(ui_backlight_on_key(&bl, false, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(1170, 1170 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Simulate input_next() timing out at t=5000 (got == false), THEN before ui_backlight_step() runs,
	// user presses AND releases Display toggle: eng.held == 0, queue has queued PRESS!
	engine_press(&eng, &q, 1u, 5010);
	engine_press(&eng, &q, 0u, 5050);
	CHECK(eng.held == 0 && q_pending(&q));

	// ui_backlight_step() on that timeout pass wakes the screen AND latches wake_swallow via queue_pending
	in = base_in(5060, 5060 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(bl.wake_swallow);

	// Next UI loop iteration pops the queued ACT_DISPLAY_TOGGLE PRESS: MUST be swallowed!
	CHECK(q_pop(&q, &ev) && ev.action == ACT_DISPLAY_TOGGLE && ev.gesture == GESTURE_PRESS);
	CHECK(!ui_backlight_on_key(&bl, false, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	CHECK(!bl.wake_swallow);
	in = base_in(5070, 5070 - eng.last_activity_ms, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 100);	// stays lit!

	// Same race after a NATURAL backlight timeout (not early_sleep): queued Display toggle must NOT re-darken
	in = base_in(50000, 50000 - eng.last_activity_ms, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 0);
	engine_press(&eng, &q, 1u, 51000);
	engine_press(&eng, &q, 0u, 51040);
	CHECK(eng.held == 0 && q_pending(&q));
	in = base_in(51050, 51050 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(bl.wake_swallow);
	CHECK(q_pop(&q, &ev) && ev.action == ACT_DISPLAY_TOGGLE && ev.gesture == GESTURE_PRESS);
	CHECK(!ui_backlight_on_key(&bl, false, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(51060, 51060 - eng.last_activity_ms, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Subsequent tap on the now-lit screen IS delivered and darkens cleanly
	engine_press(&eng, &q, 1u, 52000);
	engine_press(&eng, &q, 0u, 52050);
	CHECK(q_pop(&q, &ev) && ev.action == ACT_DISPLAY_TOGGLE && ev.gesture == GESTURE_PRESS);
	CHECK(ui_backlight_on_key(&bl, false, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(52060, 52060 - eng.last_activity_ms, eng.press_seq);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
}

// 8. Regression B (PR #532 Codex Spec): locked radio with dark timed-out screen + held unlock key (*).
//    The key-down wakes the backlight on a timeout tick, then GESTURE_LONG arrives while still held;
//    with act_while_dark == true (ui_app_key_while_dark allows held unlock while locked), unlock MUST pass through.
static void test_regression_b_locked_wake_and_unlock_hold(void)
{
	static const keymap_entry_t km[] = {
		{ .bit = 0, .short_action = ACT_QUICK, .long_action = ACT_QUICK, .raw_edges = false },
	};
	input_engine_t eng;
	ev_queue_t q;
	ui_backlight_t bl;
	memset(&q, 0, sizeof q);
	input_engine_init(&eng, km, 1, 1000);
	engine_press(&eng, &q, 0, 1000);
	ui_backlight_init(&bl, 1000);

	ui_backlight_in_t in = base_in(1020, 0, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Natural backlight timeout -> dark
	in = base_in(50000, 50000 - eng.last_activity_ms, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// User presses and holds * (ACT_QUICK) starting at t=60000
	engine_press(&eng, &q, 1u, 60000);
	CHECK(eng.held != 0 && !q_pending(&q));

	// UI tick at t=60100 (input_next timeout during hold): wakes backlight and latches wake_swallow
	in = base_in(60100, 60100 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(bl.wake_swallow);

	// Hold crosses INPUT_LONG_MS (600 ms): input_engine emits ACT_QUICK GESTURE_LONG
	input_engine_step(&eng, 1u, 0, 60620, q_emit, &q);
	input_event_t ev;
	CHECK(q_pop(&q, &ev) && ev.action == ACT_QUICK && ev.gesture == GESTURE_LONG);

	// While locked, ui_app_key_while_dark(&ev) is true for held unlock -> MUST be delivered!
	CHECK(ui_backlight_on_key(&bl, true, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));

	// Releasing * emits no PRESS (long_done == true) and clears wake_swallow on next tick
	engine_press(&eng, &q, 0u, 60700);
	CHECK(!q_pending(&q));
	in = base_in(60720, 60720 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(!bl.wake_swallow);
}

// 9. Regression C (PR #532 Claude Standards): Monitor raw-edge key with hold = Display toggle (DMR/NXDN/P25).
//    Holding SK1 emits DOWN -> LONG(ACT_DISPLAY_TOGGLE, 1) which darkens the screen; releasing SK1 emits
//    UP(ACT_MONITOR, 1), which MUST be delivered without relighting the screen.
static void test_regression_c_monitor_hold_display_toggle_release_stays_dark(void)
{
	static const keymap_entry_t km[] = {
		{ .bit = 0, .short_action = ACT_MONITOR, .long_action = ACT_DISPLAY_TOGGLE, .raw_edges = true },
	};
	input_engine_t eng;
	ev_queue_t q;
	ui_backlight_t bl;
	memset(&q, 0, sizeof q);
	input_engine_init(&eng, km, 1, 1000);
	engine_press(&eng, &q, 0, 1000);
	ui_backlight_init(&bl, 1000);

	ui_backlight_in_t in = base_in(1020, 0, eng.press_seq);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Press Monitor side key down -> GESTURE_DOWN emitted, press_seq increments once
	engine_press(&eng, &q, 1u, 2000);
	uint32_t seq_at_down = eng.press_seq;
	input_event_t ev;
	CHECK(q_pop(&q, &ev) && ev.action == ACT_MONITOR && ev.gesture == GESTURE_DOWN);
	CHECK(ui_backlight_on_key(&bl, true, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(2020, 2020 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Hold past INPUT_LONG_MS (600 ms) -> GESTURE_LONG(ACT_DISPLAY_TOGGLE, value=1), press_seq unchanged
	input_engine_step(&eng, 1u, 0, 2620, q_emit, &q);
	CHECK(eng.press_seq == seq_at_down);
	CHECK(q_pop(&q, &ev) && ev.action == ACT_DISPLAY_TOGGLE && ev.gesture == GESTURE_LONG && ev.value == 1);
	CHECK(ui_backlight_on_key(&bl, false, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(2630, 2630 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	CHECK(bl.early_sleep);

	// Release Monitor key -> GESTURE_UP(ACT_MONITOR, value=1), press_seq STILL unchanged!
	engine_press(&eng, &q, 0u, 2750);
	CHECK(eng.press_seq == seq_at_down);
	CHECK(q_pop(&q, &ev) && ev.action == ACT_MONITOR && ev.gesture == GESTURE_UP && ev.value == 1);

	// GESTURE_UP MUST be delivered (so raw-edge key never sticks) AND MUST NOT clear early_sleep / relight!
	CHECK(ui_backlight_on_key(&bl, true, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	CHECK(bl.early_sleep);
	in = base_in(2760, 2760 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	in.queue_pending = q_pending(&q);
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Next physical press DOES increment press_seq and wakes normally
	engine_press(&eng, &q, 1u, 5000);
	CHECK(eng.press_seq == seq_at_down + 1u);
	CHECK(q_pop(&q, &ev) && ev.action == ACT_MONITOR && ev.gesture == GESTURE_DOWN);
	CHECK(ui_backlight_on_key(&bl, true, ev.gesture == GESTURE_UP, false, eng.held != 0, q_pending(&q)));
	in = base_in(5020, 5020 - eng.last_activity_ms, eng.press_seq);
	in.any_key_held = eng.held != 0;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

// Screen off key Until pressed: after Display toggle only Display toggle or an alarm lights the screen
static void test_stay_off(void)
{
	ui_backlight_t bl;
	ui_backlight_init(&bl, 1000);
	ui_backlight_in_t in = base_in(1000, 0, 1);
	in.stay_off = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	in.sleep_req = true;
	in.view_holds = true;	// even while a call holds the screen
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Calls, banners, keys and host activity leave it dark, and keys are delivered
	in = base_in(2000, 0, 2);
	in.stay_off = true;
	in.view_holds = in.ui_wake = in.ui_holds = true;
	CHECK(ui_backlight_on_key(&bl, false, false, false, false, false));
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(90000, 88000, 3);
	in.stay_off = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Display toggle again: lit, with the timeout starting over; the held key's later events are swallowed
	CHECK(ui_backlight_on_key(&bl, false, false, false, true, false));
	in = base_in(90100, 0, 4);
	in.stay_off = true;
	in.sleep_req = true;
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
	CHECK(!bl.latched && bl.wake_swallow);
	CHECK(!ui_backlight_on_key(&bl, false, false, false, true, false));
	in = base_in(100100, 10000, 4);
	in.stay_off = true;
	CHECK(ui_backlight_step(&bl, &in) == 20);

	// An alarm ends it, also when it arrives with the toggle
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(200000, 90000, 4);
	in.stay_off = in.relight = in.ui_wake = true;
	CHECK(ui_backlight_step(&bl, &in) == 100 && !bl.latched);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 100 && !bl.latched);

	// Setting turned off while dark (over the host link): a call lights it again
	in = base_in(201000, 0, 4);
	in.stay_off = in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	in = base_in(202000, 0, 4);
	in.view_holds = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// A restart starts lit
	ui_backlight_init(&bl, 0);
	in = base_in(0, 0, 0);
	in.stay_off = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

int main(void)
{
	test_stay_off();
	test_lit_darkens_and_wakes_without_action();
	test_dark_wake_slow_tap_release_swallowed();
	test_long_press_display_toggle_stays_dark_on_release();
	test_dim_never_and_dim_only_settings();
	test_held_on_stays_lit_and_wakes_from_dark();
	test_live_keys_act_while_dark();
	test_regression_a_queued_display_toggle_after_timeout();
	test_regression_b_locked_wake_and_unlock_hold();
	test_regression_c_monitor_hold_display_toggle_release_stays_dark();
	if (fails) {
		printf("%d FAIL\n", fails);
		return 1;
	}
	printf("PASS uiBacklightTest\n");
	return 0;
}
