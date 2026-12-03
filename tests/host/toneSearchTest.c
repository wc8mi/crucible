// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Receive tone search (core/radio/tone_search.c, docs/spec/radio-features.md 2.3): the candidates in tones_picker()
// order, the settle time and matches, carrier loss, the time limit, a board that can't test
#include <stdio.h>
#include "radio/tone_search.h"
#include "radio/tones.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static uint32_t now;
static subtone_t on_air;	// the tone being heard
static subtone_t detector;	// what the fake detector is set to
static int tests;

static bool same(subtone_t a, subtone_t b) { return a.type == b.type && a.value == b.value; }

// Polls every 25 ms like the radio core until the search ends or limit_ms passes
static void run(tone_search_t *s, bool carrier, uint16_t settle, uint32_t limit_ms)
{
	for (uint32_t t = 0; t < limit_ms && tone_search_running(s); t += 25u, now += 25u) {
		tone_search_step_t st = tone_search_poll(s, now, carrier, same(detector, on_air));
		if (st == TONE_SEARCH_TEST) {
			detector = tone_search_candidate(s);
			tests++;
			tone_search_tested(s, now, settle);
		}
	}
}

int main(void)
{
	tone_search_t s;

	// CTCSS: 100.0 Hz is found, and the search started from the first tone
	now = 1000;
	tests = 0;
	on_air = (subtone_t){ TONE_CTCSS, 1000 };
	tone_search_start(&s, false, now);
	CHECK(s.phase == TONE_SEARCH_WAIT);
	run(&s, true, 200, 60000);
	CHECK(s.phase == TONE_SEARCH_FOUND && same(s.found, on_air));
	CHECK(same(tones_picker(1), tone_search_candidate(&(tone_search_t){ .trial = 1 })));

	// No carrier: it waits, tries nothing, and the first carrier starts the test
	now = 0;
	tests = 0;
	tone_search_start(&s, false, now);
	run(&s, false, 0, 5000);
	CHECK(s.phase == TONE_SEARCH_WAIT && tests == 0);
	run(&s, true, 200, 25);
	CHECK(s.phase == TONE_SEARCH_CHECK && tests == 1);

	// DCS: an inverted code is found among the DCS candidates only
	now = 0;
	on_air = (subtone_t){ TONE_DCS_INV, 0754 };
	tone_search_start(&s, true, now);
	run(&s, true, 150, 179000);
	CHECK(s.phase == TONE_SEARCH_FOUND && same(s.found, on_air));

	// A tone no candidate matches: every CTCSS tone tried once, then NONE
	now = 0;
	tests = 0;
	on_air = (subtone_t){ TONE_CTCSS, 1 };
	tone_search_start(&s, false, now);
	run(&s, true, 200, 179000);
	CHECK(s.phase == TONE_SEARCH_NONE && tests == (int)TONES_CTCSS_COUNT);

	// The time limit ends a search with no signal
	now = 0;
	tone_search_start(&s, false, now);
	run(&s, false, 200, TONE_SEARCH_LIMIT_MS + 100u);
	CHECK(s.phase == TONE_SEARCH_NONE);

	// A board that can't test ends it at once
	now = 0;
	tone_search_start(&s, false, now);
	run(&s, true, 0, 1000);
	CHECK(s.phase == TONE_SEARCH_NONE);

	// Cancel says whether one was running
	tone_search_start(&s, false, 0);
	CHECK(tone_search_cancel(&s) && s.phase == TONE_SEARCH_IDLE);
	CHECK(!tone_search_cancel(&s));

	if (failures == 0)
		printf("toneSearchTest: all passed\n");
	return failures != 0;
}
