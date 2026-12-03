// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// Receive tone search (tone_search.h)
#include "config.h"
#if CONFIG_TONE_SEARCH

#include "tone_search.h"
#include "tones.h"

// tones_picker() order: 0 none, 1..50 CTCSS, then each DCS code normal and inverted
#define FIRST_CTCSS	1u
#define FIRST_DCS	(1u + TONES_CTCSS_COUNT)

static uint16_t last_trial(const tone_search_t *s)
{
	return s->dcs ? TONES_PICKER_COUNT : FIRST_DCS;	// one past the end
}

void tone_search_start(tone_search_t *s, bool dcs, uint32_t now_ms)
{
	*s = (tone_search_t){ 0 };
	s->dcs = dcs;
	s->trial = dcs ? FIRST_DCS : FIRST_CTCSS;
	s->start_ms = s->trial_ms = now_ms;
	s->phase = TONE_SEARCH_WAIT;
}

bool tone_search_cancel(tone_search_t *s)
{
	bool running = tone_search_running(s);
	s->phase = TONE_SEARCH_IDLE;
	s->found = (subtone_t){ TONE_NONE, 0 };
	return running;
}

subtone_t tone_search_candidate(const tone_search_t *s)
{
	return tones_picker(s->trial);
}

static tone_search_step_t end(tone_search_t *s, uint8_t phase)
{
	s->phase = phase;
	if (phase == TONE_SEARCH_FOUND) {
		s->found = tones_picker(s->trial);
	}
	return TONE_SEARCH_DONE;
}

tone_search_step_t tone_search_tested(tone_search_t *s, uint32_t now_ms, uint16_t settle_ms)
{
	if (settle_ms == 0) {
		return end(s, TONE_SEARCH_NONE);	// the receiver can't test now (not FM, asleep, transmitting)
	}
	s->settle_ms = settle_ms;
	s->trial_ms = now_ms;
	s->matches = 0;
	s->phase = TONE_SEARCH_CHECK;
	return TONE_SEARCH_STAY;
}

tone_search_step_t tone_search_poll(tone_search_t *s, uint32_t now_ms, bool carrier, bool tone_ok)
{
	if (!tone_search_running(s)) {
		return TONE_SEARCH_STAY;
	}
	if (now_ms - s->start_ms >= TONE_SEARCH_LIMIT_MS) {
		return end(s, TONE_SEARCH_NONE);
	}
	if (!carrier) {
		s->phase = TONE_SEARCH_WAIT;	// the candidate is tried again from the start when the carrier is back
		return TONE_SEARCH_STAY;
	}
	if (s->phase == TONE_SEARCH_WAIT) {
		return TONE_SEARCH_TEST;
	}
	uint32_t age = now_ms - s->trial_ms;
	if (age >= s->settle_ms) {
		s->matches = tone_ok ? (uint8_t)(s->matches + 1u) : 0;
		if (s->matches >= TONE_SEARCH_MATCHES) {
			return end(s, TONE_SEARCH_FOUND);
		}
	}
	if (age >= (uint32_t)s->settle_ms + TONE_SEARCH_MARGIN_MS) {
		if (++s->trial >= last_trial(s)) {
			return end(s, TONE_SEARCH_NONE);
		}
		return TONE_SEARCH_TEST;
	}
	return TONE_SEARCH_STAY;
}

#endif
