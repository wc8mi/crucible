// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host unit tests for core/ui/ui_backlight.c (Display toggle early screen timeout and dark-wake rules)
#include <stdio.h>
#include <stdlib.h>
#include "ui/ui_backlight.h"
#include "radio/battery.h"

static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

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
	CHECK(ui_backlight_on_key(&bl, false, false, false, false));
	in = base_in(1100, 0, 2);
	in.sleep_req = true;
	CHECK(ui_backlight_step(&bl, &in) == 0);
	CHECK(!batt_key_light(bl.pct, 100));

	// Stays dark while idle and no wake source arrives
	in = base_in(5000, 3900, 2);
	CHECK(ui_backlight_step(&bl, &in) == 0);

	// Fast tap while dark (event arrives before a tick wakes the screen):
	// wake tap is swallowed (does NOT run Display toggle or any command), screen wakes at normal brightness
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false));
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
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false));
	CHECK(!bl.wake_swallow);
	in = base_in(5120, 0, 3);
	CHECK(ui_backlight_step(&bl, &in) == 100);

	// Subsequent tap on the now-lit screen IS delivered normally
	CHECK(ui_backlight_on_key(&bl, false, false, false, false));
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
	CHECK(!ui_backlight_on_key(&bl, false, false, false, false));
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
	CHECK(ui_backlight_on_key(&bl, false, false, false, false));	// dim is NOT dark: event is delivered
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
	CHECK(ui_backlight_on_key(&bl, true, false, true, false));
	in = base_in(2000, 0, 3);
	in.any_key_held = true;
	CHECK(ui_backlight_step(&bl, &in) == 100);
}

int main(void)
{
	test_lit_darkens_and_wakes_without_action();
	test_dark_wake_slow_tap_release_swallowed();
	test_long_press_display_toggle_stays_dark_on_release();
	test_dim_never_and_dim_only_settings();
	test_held_on_stays_lit_and_wakes_from_dark();
	test_live_keys_act_while_dark();
	if (fails) {
		printf("%d FAIL\n", fails);
		return 1;
	}
	printf("PASS uiBacklightTest\n");
	return 0;
}
