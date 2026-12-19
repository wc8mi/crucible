// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Backlight sleep / wake state machine (ui_backlight.h)
#include "ui/ui_backlight.h"
#include <string.h>
#include "radio/battery.h"

void ui_backlight_init(ui_backlight_t *b, uint32_t now_ms)
{
	memset(b, 0, sizeof *b);
	b->pct = 0xFFu;
	b->radio_active_ms = now_ms;
}

bool ui_backlight_on_key(ui_backlight_t *b, bool act_while_dark, bool is_release,
			 bool held_by_test, bool any_key_held, bool queue_pending)
{
	// A key release (GESTURE_UP) never wakes a dark screen (e.g. releasing a Monitor key whose LONG
	// action just triggered Display toggle) and is always delivered so raw-edge keys never stick.
	if (is_release) {
		if (b->wake_swallow && !any_key_held && !queue_pending)
			b->wake_swallow = false;
		return true;
	}
	// Latched off: every key does its job with the screen dark, and only ui_backlight_step ends the latch
	if (b->latched && !held_by_test)
		return true;
	bool was_dark = b->pct == 0 && !held_by_test;
	bool swallow = was_dark || b->wake_swallow;
	if (was_dark) {
		b->early_sleep = false;
		b->wake_consumed = true;
		if (any_key_held)
			b->wake_swallow = true;
	}
	if (b->wake_swallow && !any_key_held && !queue_pending)
		b->wake_swallow = false;
	if (swallow && !act_while_dark)
		return false;
	return true;
}

uint8_t ui_backlight_step(ui_backlight_t *b, const ui_backlight_in_t *in)
{
	bool wake_consumed = b->wake_consumed;
	b->wake_consumed = false;

	if (in->test_hold >= 0) {
		b->early_sleep = false;
		b->latched = false;
		b->wake_swallow = false;
		b->pct = (uint8_t)in->test_hold;
		return b->pct;
	}

	bool held_on = in->view_holds || in->ui_holds;
	// A call ending restarts the normal timeout everywhere (ADR 015 D8)
	if (b->was_view_holds && !in->view_holds)
		b->radio_active_ms = in->now_ms;
	else if (in->view_holds || in->ui_wake)
		b->radio_active_ms = in->now_ms;
	b->was_view_holds = in->view_holds;

	if (!in->stay_off)
		b->latched = false;
	if (b->latched) {
		if (!in->sleep_req && !in->relight) {
			b->pct = 0;
			return 0;
		}
		// Toggled back on (also with the keys locked), or an alarm: lit, with the timeout starting over
		b->latched = false;
		b->early_sleep = false;
		b->radio_active_ms = in->now_ms;
		b->wake_swallow = in->any_key_held;
		b->pct = batt_backlight_pct(in->brightness, in->dim_s, in->off_s, 0, in->batt_level);
		return b->pct;
	}

	if (b->early_sleep && (held_on || in->ui_wake || in->activity_seq != b->sleep_seq))
		b->early_sleep = false;

	// stay_off darkens during a call or over a banner too: the user asked for dark until the next press
	if (in->sleep_req && !in->relight && (in->stay_off || (!held_on && !in->ui_wake))) {
		b->early_sleep = true;
		b->latched = in->stay_off;
		b->sleep_seq = in->activity_seq;
		b->wake_swallow = false;
		b->pct = 0;
		return 0;
	}

	if (b->early_sleep) {
		b->pct = 0;
		return 0;
	}

	uint32_t idle = in->idle_ms;
	uint32_t since_radio = in->now_ms - b->radio_active_ms;
	if (since_radio < idle)
		idle = since_radio;
	if (in->ui_holds)
		idle = 0;

	uint8_t next = batt_backlight_pct(in->brightness, in->dim_s, in->off_s, idle, in->batt_level);

	// A physical key pressed while dark can wake the backlight on a timeout tick before its gesture
	// reaches ui_backlight_on_key() — either while still held (any_key_held) or after it already
	// released and queued its PRESS event (queue_pending). Swallow its pending gesture(s) so the
	// wake tap runs no command and does not darken again.
	if (b->pct == 0 && next > 0 && !wake_consumed && (in->any_key_held || in->queue_pending)) {
		b->wake_swallow = true;
	} else if (b->wake_swallow && !in->any_key_held && !in->queue_pending) {
		b->wake_swallow = false;
	}

	b->pct = next;
	return next;
}
