// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The DB25-D's speaker source (PTC18) and line out gain in every radio state (boards/db25d/audio_route_db25d.h): the
// options off give the levels the code had before the FM line out route; with it, FM receive leaves through the line
// out at the FM receive level and a beep takes the volume's gain while it plays
#include <stdio.h>
#include "audio_route_db25d.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	for (unsigned bits = 0; bits < 16; bits++) {
		db25d_audio_state_t s = { .fm = bits & 1, .pcm = bits & 2, .vol_code = 61, .fm_code = 52 };
		bool line_out = bits & 4, spk_switch = bits & 8;
		db25d_audio_route_t r = db25d_audio_route(s, line_out, spk_switch);
		if (!line_out) {
			// Before the route: PTC18 high in FM without a beep (or always with the switch), the volume's gain
			CHECK(r.audio_switch == ((s.fm && !s.pcm) || spk_switch));
			CHECK(r.line_out == 61);
		} else {
			// FM receive on the line out: PTC18 low unless the old DMR switch forces it high
			CHECK(r.audio_switch == spk_switch);
			CHECK(r.line_out == (s.fm && !s.pcm ? 52 : 61));
		}
	}
	printf(failures ? "# FAILED (%d failures)\n" : "# audioRouteDb25dTest PASSED\n", failures);
	return failures != 0;
}
