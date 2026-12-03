// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The DB25-D's speaker source (PTC18) and line out gain in every radio state (boards/db25d/audio_route_db25d.h): the
// options off give the levels the code had before the FM line out route; with it, FM receive leaves through the line
// out at its own gain and a beep takes the PCM path's while it plays. Then the volume curve both gains follow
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

	// The volume curve on the line out, at the core's 16 steps and at 32 (Regula u91), for every FM receive level and the
	// PCM path's top: the top step at the top, each step at least one register code (1 dB) over the one below, never
	// under the register's -31 dB; step 1 at the full span below the top, or at -31 dB where the span would pass it.
	// From the board's constants, so a lowered top keeps the test
	CHECK(DB25D_FM_RX_LEVEL_DEFAULT_DB <= DB25D_FM_RX_LEVEL_TOP_DB &&
	      DB25D_FM_RX_LEVEL_DEFAULT_DB % DB25D_FM_RX_LEVEL_STEP_DB == 0);
	CHECK(DB25D_PCM_VOL_TOP_DB <= 32 && DB25D_FM_RX_LEVEL_TOP_DB <= 32);	// the register's top
	static const unsigned counts[] = { 16, 32 };
	for (unsigned c = 0; c < 2; c++) {
		unsigned steps = counts[c];
		int tops = DB25D_FM_RX_LEVEL_TOP_DB > DB25D_PCM_VOL_TOP_DB ? DB25D_FM_RX_LEVEL_TOP_DB : DB25D_PCM_VOL_TOP_DB;
		for (int top = 0; top <= tops; top++) {
			CHECK(db25d_line_out_db(steps, steps, top) == top);
			CHECK(db25d_line_out_db10(0, steps, top) == DB25D_LINE_OUT_FLOOR_DB10);
			for (unsigned s = 2; s <= steps; s++)
				CHECK(db25d_line_out_db(s, steps, top) >= db25d_line_out_db(s - 1, steps, top) + 1);
			int bottom = db25d_line_out_db(1, steps, top);
			CHECK(bottom >= -31);
			int want10 = top * 10 - DB25D_VOL_SPAN_DB10;
			CHECK(db25d_line_out_db10(1, steps, top) ==
			      (want10 < DB25D_LINE_OUT_FLOOR_DB10 ? DB25D_LINE_OUT_FLOOR_DB10 : want10));
			CHECK(bottom <= top - 31);	// at least 31 dB down at step 1, 40 or more from a top of +9
			if (top >= 9)
				CHECK(bottom <= top - 40);
		}
	}
	// The numbers the docs give (hardware-db25d.md 3.3), at a top of +12 and +6: from +12 the span ends at the floor
	CHECK(db25d_line_out_db10(31, 32, 12) == 106 && db25d_line_out_db10(1, 32, 12) == -310);
	CHECK(db25d_line_out_db10(15, 16, 12) == 91 && db25d_line_out_db10(8, 16, 12) == -109);
	CHECK(db25d_line_out_db10(31, 32, 6) == 48 && db25d_line_out_db10(1, 32, 6) == -310);

	printf(failures ? "# FAILED (%d failures)\n" : "# audioRouteDb25dTest PASSED\n", failures);
	return failures != 0;
}
