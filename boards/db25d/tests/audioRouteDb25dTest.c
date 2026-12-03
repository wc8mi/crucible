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
	// PCM path's level, from the board's constants so a changed level keeps the test: the floor at step 1, the level
	// given at the default step (steps / 2), DB25D_VOL_BOOST_DB more at the top (clamped at the register's +32 dB), never
	// falling. Below the default every step is at least one register code (1 dB) up; above it, at 16 steps too, while
	// at 32 the boost's 0.75 dB a step repeats codes, so only "never falling" holds there
	CHECK(DB25D_FM_RX_LEVEL_DEFAULT_DB <= DB25D_FM_RX_LEVEL_TOP_DB &&
	      DB25D_FM_RX_LEVEL_DEFAULT_DB % DB25D_FM_RX_LEVEL_STEP_DB == 0);
	CHECK(DB25D_PCM_VOL_DEFAULT_DB >= 0 && DB25D_PCM_VOL_DEFAULT_DB + DB25D_VOL_BOOST_DB <= 32);
	static const unsigned counts[] = { 16, 32 };
	for (unsigned c = 0; c < 2; c++) {
		unsigned steps = counts[c], def = steps / 2u;
		int levels = DB25D_FM_RX_LEVEL_TOP_DB > DB25D_PCM_VOL_DEFAULT_DB ? DB25D_FM_RX_LEVEL_TOP_DB
										: DB25D_PCM_VOL_DEFAULT_DB;
		for (int a = 0; a <= levels; a++) {
			int top = a + DB25D_VOL_BOOST_DB > 32 ? 32 : a + DB25D_VOL_BOOST_DB;
			CHECK(db25d_line_out_db10(0, steps, a) == DB25D_LINE_OUT_FLOOR_DB10);
			CHECK(db25d_line_out_db(1, steps, a) == -31);
			CHECK(db25d_line_out_db(def, steps, a) == a);
			CHECK(db25d_line_out_db(steps, steps, a) == top);
			for (unsigned s = 2; s <= steps; s++) {
				int lo = db25d_line_out_db(s - 1, steps, a), hi = db25d_line_out_db(s, steps, a);
				CHECK(hi >= lo);
				if (s <= def || steps <= 16)
					CHECK(hi >= lo + 1 || hi == 32);
			}
		}
	}
	// The numbers the docs give (hardware-db25d.md 3.3): PCM at 32 steps, 0 dB at step 16 as before u57, +12 at 32,
	// 2.07 dB a step below; FM at +6
	const int boost = DB25D_VOL_BOOST_DB * 10;	// 120 as shipped: 7.5 tenths a step at 32 steps, 15 at 16
	CHECK(db25d_line_out_db10(16, 32, 0) == 0 && db25d_line_out_db10(32, 32, 0) == boost);
	CHECK(db25d_line_out_db10(15, 32, 0) == -21 && db25d_line_out_db10(17, 32, 0) == (boost + 8) / 16);
	CHECK(db25d_line_out_db10(8, 16, 0) == 0 && db25d_line_out_db10(7, 16, 0) == -44 &&
	      db25d_line_out_db10(9, 16, 0) == (boost + 4) / 8);
	CHECK(db25d_line_out_db10(16, 32, 6) == 60 && db25d_line_out_db10(32, 32, 6) == 60 + boost);
	CHECK(db25d_line_out_db10(32, 32, 24) == DB25D_LINE_OUT_TOP_DB10);	// a level of +24 would clamp at +32

	printf(failures ? "# FAILED (%d failures)\n" : "# audioRouteDb25dTest PASSED\n", failures);
	return failures != 0;
}
