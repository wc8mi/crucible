// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// Receive tone search (CONFIG_TONE_SEARCH; docs/spec/radio-features.md 2.3): finds the CTCSS tone or DCS code of the FM
// signal being heard. It tries one standard tone or code at a time on the receiver's own tone detector
// (hal_radio_t.rx_tone_test) while a carrier is heard, and stops at the first that matches on TONE_SEARCH_MATCHES polls
// in a row. The method is that of the tone search in the GPL fork credited in CREDITS.md (issue50-tone-search,
// aae744f4); here the board says how long its detector needs to settle, so slow (software) detectors and fast (RF chip)
// ones both work.
//
// A plain state machine: no hardware, no RTOS. The radio core polls it every RADIO_POLL_MS with the carrier and the
// detector's verdict, points the detector at tone_search_candidate() when a poll says TONE_SEARCH_TEST, and gives the
// board's settle time to tone_search_tested().
#ifndef RADIO_TONE_SEARCH_H
#define RADIO_TONE_SEARCH_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_radio.h"

// What a search does now (radio_view_t.tone_search)
typedef enum {
	TONE_SEARCH_IDLE,	// not searching
	TONE_SEARCH_WAIT,	// searching, no carrier: the current candidate waits for one
	TONE_SEARCH_CHECK,	// searching, a candidate is on the detector
	TONE_SEARCH_FOUND,	// done: found holds the tone or code
	TONE_SEARCH_NONE,	// done: nothing matched, or the time ran out
} tone_search_phase_t;

// What the caller does after a poll
typedef enum {
	TONE_SEARCH_STAY,	// nothing
	TONE_SEARCH_TEST,	// point the detector at tone_search_candidate(), then call tone_search_tested()
	TONE_SEARCH_DONE,	// the search ended (FOUND or NONE): put the channel's own RX tone back on the detector
} tone_search_step_t;

#define TONE_SEARCH_MATCHES	3u		// polls in a row with a match, after the settle time
#define TONE_SEARCH_MARGIN_MS	100u		// a candidate's window: the settle time, then this long for the matches
#define TONE_SEARCH_LIMIT_MS	180000u		// the whole search, carrier or not

typedef struct {
	uint8_t phase;		// tone_search_phase_t
	bool dcs;		// DCS codes (normal and inverted), else CTCSS tones
	uint8_t matches;
	uint16_t trial;		// tones_picker() index of the candidate
	uint16_t settle_ms;	// the board's settle time for it
	uint32_t start_ms, trial_ms;
	subtone_t found;	// FOUND: the tone or code
} tone_search_t;

// Start a search over CTCSS tones (dcs false) or DCS codes. The first candidate goes on the detector once a carrier
// is heard
void tone_search_start(tone_search_t *s, bool dcs, uint32_t now_ms);
// End it without a result (IDLE). Returns whether a search was running, so the caller puts the channel's tone back
bool tone_search_cancel(tone_search_t *s);
// While searching (WAIT or CHECK)
static inline bool tone_search_running(const tone_search_t *s)
{
	return s->phase == TONE_SEARCH_WAIT || s->phase == TONE_SEARCH_CHECK;
}
// One poll: carrier heard (the squelch's carrier test), tone_ok the detector's verdict for the current candidate
tone_search_step_t tone_search_poll(tone_search_t *s, uint32_t now_ms, bool carrier, bool tone_ok);
// The candidate a TEST step asks for
subtone_t tone_search_candidate(const tone_search_t *s);
// The board took the candidate (settle_ms > 0: its detector's settle time) or can't test now (0: the search ends,
// NONE). Returns DONE when it ended
tone_search_step_t tone_search_tested(tone_search_t *s, uint32_t now_ms, uint16_t settle_ms);

#endif
