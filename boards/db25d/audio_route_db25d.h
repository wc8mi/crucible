// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the speaker amplifier hears and the HR_C7000 line out's gain in each radio state (radio_db25d.c
// speaker_source and line_out_apply; hardware-db25d.md 3.3). Table-free, so the host test
// (boards/db25d/tests/audioRouteDb25dTest.c) checks it. The board options:
// - fm_line_out: FM receive leaves through the modem's codec line out, as DMR voice does (the main chip's AF is the
//   modem's input, the modem's FM playback, AUDIO_CONTROL b6, plays it); otherwise the main chip's AF goes straight to
//   the amplifier (PTC18 high), as before
// - dmr_spk_switch: PTC18 stays high in DMR (the build before the stock trace)
#ifndef DB25D_AUDIO_ROUTE_H
#define DB25D_AUDIO_ROUTE_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	bool fm;		// FM mode (else DMR)
	bool pcm;		// a beep or DMR voice plays through the codec (the modem's PCM ring)
	uint8_t vol_code;	// the line out gain code the volume step gives the PCM path (hrc7000_dac_code)
	uint8_t fm_code;	// the line out gain code of the FM receive level (hrc7000_dac_code)
} db25d_audio_state_t;

typedef struct {
	bool audio_switch;	// PTC18's level: high for the main chip's AF, low for the modem's line out
	uint8_t line_out;	// the line out gain code (GCR_DACL bits 5:0)
} db25d_audio_route_t;

static inline db25d_audio_route_t db25d_audio_route(db25d_audio_state_t s, bool fm_line_out, bool dmr_spk_switch)
{
	// FM receive on the line out takes the FM receive level; a beep in FM takes the volume's gain while it plays, as in
	// DMR, so beeps keep the level the core set for them (radio-features.md 4)
	bool fm_on_line = s.fm && fm_line_out && !s.pcm;
	return (db25d_audio_route_t){
		.audio_switch = (s.fm && !s.pcm && !fm_line_out) || dmr_spk_switch,
		.line_out = fm_on_line ? s.fm_code : s.vol_code,
	};
}

// The curve's levels, one line each to change if a step distorts at the speaker (the host test follows them).
// The PCM path (DMR, P25, NXDN, YSF and M17 voice, beeps) at the default volume step: 0 dB, the line out gain it had
// there before the curve. Digital voice reaches the line out at the RX AGC's target (board.c rx_agc_default_db,
// -27 dBFS). Not measured at the speaker (INF)
#ifndef DB25D_PCM_VOL_DEFAULT_DB
#define DB25D_PCM_VOL_DEFAULT_DB	0
#endif
// Above the default step, both paths rise this much more to the top step (the PCM path's +12 dB top, as before)
#ifndef DB25D_VOL_BOOST_DB
#define DB25D_VOL_BOOST_DB	12
#endif
// Settings > Sound > FM receive level (hal_radio_t.fm_rx_level): FM's line out gain at the default volume step, 0 up to
// the top in 2 dB steps (Regula u57: the owner found +12 too quiet at 32 steps and asked for up to +24). The default is
// a starting point: the level that makes FM as loud as digital voice at the same step is picked by ear, not measured
// (hardware-db25d.md 3.3)
#ifndef DB25D_FM_RX_LEVEL_TOP_DB
#define DB25D_FM_RX_LEVEL_TOP_DB	24
#endif
#ifndef DB25D_FM_RX_LEVEL_STEP_DB
#define DB25D_FM_RX_LEVEL_STEP_DB	2
#endif
#ifndef DB25D_FM_RX_LEVEL_DEFAULT_DB
#define DB25D_FM_RX_LEVEL_DEFAULT_DB	6
#endif

// The line out's volume curve (hardware-db25d.md 3.3), one shape for FM and the PCM path, in two even pieces: from the
// register's floor (-31 dB) at step 1 up to anchor_db at the default step (steps / 2: 8 of 16, 16 of 32), then
// DB25D_VOL_BOOST_DB more up to the top step, clamped at the register's +32 dB. Below the default every step is at
// least one register code (1 dB) over the one below as long as anchor_db + 31 covers the steps there (it does from
// 0 dB at up to 32 steps); above it the boost's 12 dB over 16 steps at 32 is 0.75 dB a step, so some of those steps
// give the same register code. In tenths of a dB; step 0 (mute) gives the floor
#define DB25D_LINE_OUT_FLOOR_DB10	(-310)
#define DB25D_LINE_OUT_TOP_DB10		320
static inline int16_t db25d_line_out_db10(unsigned step, unsigned steps, int anchor_db)
{
	int anchor = anchor_db * 10, v;
	if (step == 0 || steps < 2)
		return (int16_t)(steps < 2 && step != 0 ? anchor : DB25D_LINE_OUT_FLOOR_DB10);
	if (step > steps)
		step = steps;
	unsigned def = steps / 2u;
	if (step <= def) {
		int rise = anchor - DB25D_LINE_OUT_FLOOR_DB10;	// from the floor at step 1 to the anchor at the default
		v = def <= 1u ? anchor
			      : DB25D_LINE_OUT_FLOOR_DB10 + (rise * (int)(step - 1u) + (int)(def - 1u) / 2) / (int)(def - 1u);
	} else {
		v = anchor + (DB25D_VOL_BOOST_DB * 10 * (int)(step - def) + (int)(steps - def) / 2) / (int)(steps - def);
	}
	return (int16_t)(v > DB25D_LINE_OUT_TOP_DB10 ? DB25D_LINE_OUT_TOP_DB10 : v < DB25D_LINE_OUT_FLOOR_DB10
										     ? DB25D_LINE_OUT_FLOOR_DB10 : v);
}

// The same in whole dB, rounded to the nearest, for the register (hrc7000_dac_code)
static inline int db25d_line_out_db(unsigned step, unsigned steps, int anchor_db)
{
	int db10 = db25d_line_out_db10(step, steps, anchor_db);
	return db10 >= 0 ? (db10 + 5) / 10 : -((-db10 + 5) / 10);
}

#endif
