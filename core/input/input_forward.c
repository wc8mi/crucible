// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
#include "config.h"
#include "input/input_forward.h"
#include "radio/radio.h"

void input_forward(const input_event_t *ev, bool ptt_blocked, uint32_t mark)
{
	if (ev->action == ACT_PTT && (ev->gesture == GESTURE_UP || (ev->gesture == GESTURE_DOWN && !ptt_blocked))) {
		// These edges join physical and injected inputs. Calibration has its own physical edge.
		radio_req_press(RADIO_PRESS_KEY, ev->gesture == GESTURE_DOWN, mark);
#if CONFIG_FM_TX_TONES
	} else if (ev->action == ACT_TONE_BURST &&
			(ev->gesture == GESTURE_UP || (ev->gesture == GESTURE_DOWN && !ptt_blocked))) {
		radio_req_press(RADIO_PRESS_BURST_KEY, ev->gesture == GESTURE_DOWN, mark);
#endif
	} else if (ev->action == ACT_MONITOR && (ev->gesture == GESTURE_DOWN || ev->gesture == GESTURE_UP)) {
		if (ev->gesture == GESTURE_UP && ev->value != 0) {
			radio_req_monitor_held_up();	// its hold function ran: not a press (DMR doesn't toggle)
		} else {
			radio_req_monitor(ev->gesture == GESTURE_DOWN);
		}
	}
}
