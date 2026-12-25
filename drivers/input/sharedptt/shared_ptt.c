// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// PTT on a pin shared with the serial line (shared_ptt.h)
#include "input/sharedptt/shared_ptt.h"

// The line taken at its word: no sound of the radio's own on it
static bool judge(shared_ptt_t *s, bool pin_low, const shared_ptt_line_t *line, uint32_t now_ms)
{
	(void)plug_ptt_pressed(&s->arm, pin_low, now_ms);	// only its arm: the idle high since start-up
	if (!pin_low) {
		s->state = SHARED_PTT_UP;
		s->high_rx_seen = line->rx_seen;
		s->high_rx_ms = line->rx_ms;
		s->high_tx_seen = line->tx_seen;
		s->high_tx_ms = line->tx_ms;
		s->after_send = false;
		s->stuck_timing = false;
		return false;
	}
	if (s->state == SHARED_PTT_UP && line->tx_seen && (uint32_t)(now_ms - line->tx_ms) < SHARED_PTT_TX_GUARD_MS) {
		s->after_send = true;
	}
	if (s->state == SHARED_PTT_NOISE) {
		return false;
	}
	// A good byte means the line carries data, whatever the state: a held key would ground it. While the radio
	// transmits, only a press already held stays trusted
	bool data = line->rx_seen && (uint32_t)(now_ms - line->rx_ms) < SHARED_PTT_QUIET_MS;
	if (data || (line->keyed && s->state != SHARED_PTT_PRESSED)) {
		s->ignored++;	// serial data, or the radio's own transmission on the line
		// A held press ended while keyed is the radio's own RF on the line, not a let-go key: released until it reads
		// high, as after noise (no re-press into its own RF, and the radio's answer to the garbage isn't the latch)
		s->state = (line->keyed && s->state == SHARED_PTT_PRESSED) ? SHARED_PTT_NOISE : SHARED_PTT_UP;
		if (data) {
			s->stuck_timing = false;	// good bytes arrive: the line isn't clamped
		}
		return false;
	}
	uint16_t flagged = (uint16_t)line->flagged;
	if (s->state == SHARED_PTT_PRESSED) {
		if (flagged == s->flagged) {
			return true;
		}
		if ((uint32_t)(now_ms - s->low_ms) < SHARED_PTT_SETTLE_MS) {
			s->flagged = flagged;	// the press's own break or bounce
			return true;
		}
		// A character on a line the key should hold low: the key is up, the line is picking up noise
		s->state = SHARED_PTT_NOISE;
		if (s->noise_releases != 0xFFu) {
			s->noise_releases++;
		}
		return false;
	}
	if (s->state == SHARED_PTT_UP) {
		// Both directions since the last high read: the clamp's start (shared_ptt.h). A byte alone is the key's bounce
		bool rx_since = line->rx_seen && !(s->high_rx_seen && s->high_rx_ms == line->rx_ms);
		bool tx_since = line->tx_seen && !(s->high_tx_seen && s->high_tx_ms == line->tx_ms);
		bool high_since = s->arm.armed && !(rx_since && tx_since);
		if (!high_since || s->after_send) {
			if (!s->stuck_timing) {
				s->stuck_timing = true;
				s->stuck_ms = now_ms;
			}
			return false;
		}
		s->state = SHARED_PTT_LOW;
		s->low_ms = now_ms;
		s->flagged = flagged;
	} else if (flagged != s->flagged) {
		// A character on the low line: the press's own break or bounce, or noise. The hold counts only quiet low time
		s->ignored++;
		s->low_ms = now_ms;
		s->flagged = flagged;
	}
	if ((uint32_t)(now_ms - s->low_ms) < SHARED_PTT_HOLD_MS) {
		return false;
	}
	s->state = SHARED_PTT_PRESSED;
	s->low_ms = now_ms;	// the settle time runs from the report, however late the scan
	return true;
}

// A reported press while the radio's own sound can be on the line: whether to keep it without judging the line. A low read
// with nothing received proves the key; anything else says nothing about it on a line that hears the sound
static bool sound_holds(shared_ptt_t *s, bool pin_low, const shared_ptt_line_t *line, uint32_t now_ms)
{
	uint16_t chars = (uint16_t)((uint16_t)line->flagged - s->flagged);
	bool noisy = chars != 0 || (line->rx_seen && (uint32_t)(now_ms - line->rx_ms) < SHARED_PTT_QUIET_MS);

	if (line->sound && (uint32_t)(now_ms - s->low_ms) >= SHARED_PTT_SETTLE_MS) {
		uint32_t n = (uint32_t)s->sound_chars + chars;
		s->sound_chars = n > 0xFFu ? 0xFFu : (uint8_t)n;
	}
	if (pin_low && !noisy) {
		s->proven_ms = now_ms;
		s->unsure = SHARED_PTT_SURE;
	} else {
		s->unsure = SHARED_PTT_HIDDEN;
	}
	if (pin_low || noisy) {
		s->quiet_high = false;
	} else if (!s->quiet_high) {
		s->quiet_high = true;
		s->high_ms = now_ms;
	}
	// A line that hasn't heard the sound reads the key as always
	if (s->sound_chars < SHARED_PTT_SOUND_CHARS && s->quiet_high &&
	    (uint32_t)(now_ms - s->high_ms) >= SHARED_PTT_SOUND_UP_MS) {
		return false;
	}
	if ((uint32_t)(now_ms - s->proven_ms) >= SHARED_PTT_SOUND_MAX_MS) {
		return false;
	}
	s->flagged = (uint16_t)line->flagged;	// the sound's characters, not noise on a released line
	return true;
}

bool shared_ptt_pressed(shared_ptt_t *s, bool pin_low, const shared_ptt_line_t *line, uint32_t now_ms)
{
	if (line->sound) {
		s->sound_seen = true;
		s->sound_ms = now_ms;
	} else if (s->sound_seen && (uint32_t)(now_ms - s->sound_ms) >= SHARED_PTT_SOUND_TAIL_MS) {
		s->sound_seen = false;
	}
	bool was = s->state == SHARED_PTT_PRESSED;
	if (was && s->sound_seen && sound_holds(s, pin_low, line, now_ms)) {
		return true;
	}
	bool pressed = judge(s, pin_low, line, now_ms);
	if (pressed && !was) {
		s->proven_ms = now_ms;
		s->sound_chars = 0;
		s->quiet_high = false;
	}
	if (s->unsure == SHARED_PTT_HIDDEN) {
		s->release_ms = now_ms;
		s->unsure = pressed ? SHARED_PTT_SURE : SHARED_PTT_RELEASED;
	} else if (s->unsure == SHARED_PTT_RELEASED && (uint32_t)(now_ms - s->release_ms) >= SHARED_PTT_REPORT_MS) {
		s->unsure = SHARED_PTT_SURE;
	}
	return pressed;
}

bool shared_ptt_stuck(const shared_ptt_t *s, uint32_t now_ms)
{
	return s->stuck_timing && (uint32_t)(now_ms - s->stuck_ms) >= SHARED_PTT_STUCK_MS;
}

bool shared_ptt_unsure(const shared_ptt_t *s)
{
	return s->unsure != SHARED_PTT_SURE;
}
