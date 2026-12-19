// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Backlight sleep / wake state machine shared by core/ui/ui.c, the UI simulator, and host tests.
// Display toggle acts as an early normal screen timeout. With Settings > Display > Screen off key on Until pressed
// (stay_off) the screen instead stays off until Display toggle is pressed again, or an emergency alarm lights it. Locked keys don't change that.
#ifndef UI_BACKLIGHT_H
#define UI_BACKLIGHT_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint8_t pct;			// last backlight level 0..100 (0xFF before the first step)
	uint32_t radio_active_ms;	// last timestamp a radio or UI wake source was active
	uint32_t sleep_seq;		// input activity sequence when early sleep began
	bool early_sleep;		// darkened early by Display toggle (cleared on any wake source)
	bool wake_swallow;		// a physical key woke a dark screen; swallow its gesture(s) until released
	bool wake_consumed;		// ui_backlight_on_key() already woke a dark screen on this loop pass
	bool latched;			// off until Display toggle or an alarm (stay_off). RAM only: a restart lights
	bool was_view_holds;		// previous step's view_holds: falling edge restarts the dim/off timer (ADR 015 D8)
} ui_backlight_t;

typedef struct {
	uint32_t now_ms;
	uint32_t idle_ms;		// ms since last key, encoder, or host wake activity
	uint32_t activity_seq;		// monotonic count of new key-downs, encoder detents, and host wakes
	uint8_t brightness;		// configured brightness percent (10..100)
	uint16_t dim_s;			// dim timeout in seconds, 0 = no dim
	uint16_t off_s;			// off timeout in seconds, 0 = never turn off automatically
	uint8_t batt_level;		// BATT_* level for low-battery backlight cap
	bool any_key_held;		// true while any physical key is currently held down
	bool queue_pending;		// true when another logical input event is already queued
	bool view_holds;		// radio_view_wakes(&view): playing call, open squelch, TX, sat pass, etc.
	bool ui_holds;			// UI holds the screen lit (e.g. RSSI graph open)
	bool ui_wake;			// one-shot UI wake (banner, alert, emergency, volume bar)
	bool sleep_req;			// Display toggle pressed on a screen that was not dark, or any time it is latched
	bool stay_off;			// Screen off key is Until pressed
	bool relight;			// ends a latch: an emergency alarm, or Display toggle with the keys locked (one-shot)
	int16_t test_hold;		// >= 0: backlight test override percent; < 0: normal operation
} ui_backlight_in_t;

void ui_backlight_init(ui_backlight_t *b, uint32_t now_ms);

// Called when a logical input event arrives, before deciding whether to deliver it to ui_app_key().
// act_while_dark is true for keys that act even on a dark screen (PTT, monitor, emergency, or held unlock while locked).
// is_release is true for GESTURE_UP: a key release never wakes a dark screen and is always delivered so raw-edge keys
// never stick. Returns true if the event should be delivered to ui_app_key(), false if consumed as a dark-screen wake.
bool ui_backlight_on_key(ui_backlight_t *b, bool act_while_dark, bool is_release,
			 bool held_by_test, bool any_key_held, bool queue_pending);

// Compute the target backlight percent (0..100) for this UI step and update sleep/wake state.
uint8_t ui_backlight_step(ui_backlight_t *b, const ui_backlight_in_t *in);

#endif
