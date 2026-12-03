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

// The tops of the curve, one line each to change if a step distorts at the speaker (the host test follows them):
// The PCM path's top (DMR, P25, NXDN, YSF and M17 voice, beeps): the line out gain at the top step, as before the
// curve. Digital voice reaches it at the RX AGC's target (board.c rx_agc_default_db, -27 dBFS). Not measured at the
// speaker (INF)
#ifndef DB25D_PCM_VOL_TOP_DB
#define DB25D_PCM_VOL_TOP_DB	12
#endif
// Settings > Sound > FM receive level (hal_radio_t.fm_rx_level): FM's line out gain at the top volume step, 0 dB up to
// the top in 2 dB steps (Regula u57: the owner asked for the range in real steps; +12 was a little loud, so +6 by
// default). Whether FM at +6 plays as loud as digital voice at the same step is not measured: the level is the trim
// that matches them (hardware-db25d.md 3.3)
#ifndef DB25D_FM_RX_LEVEL_TOP_DB
#define DB25D_FM_RX_LEVEL_TOP_DB	12
#endif
#ifndef DB25D_FM_RX_LEVEL_STEP_DB
#define DB25D_FM_RX_LEVEL_STEP_DB	2
#endif
#ifndef DB25D_FM_RX_LEVEL_DEFAULT_DB
#define DB25D_FM_RX_LEVEL_DEFAULT_DB	6
#endif

// The line out's volume curve (hardware-db25d.md 3.3), one shape for FM and the PCM path (DMR, P25, NXDN, YSF, M17
// voice, beeps): top_db at the top step, DB25D_VOL_SPAN_DB10 lower at step 1, even in dB between. The line out
// (GCR_DACL) goes no lower than -31 dB, so when top_db - span would pass that floor the span shrinks to end there: every
// step stays at least 1 dB (one register code) over the one below at up to 32 steps. In tenths of a dB; step 0 (mute)
// gives the floor
#define DB25D_LINE_OUT_FLOOR_DB10	(-310)
#ifndef DB25D_VOL_SPAN_DB10
#define DB25D_VOL_SPAN_DB10		465	// 1.5 dB a step at 32 steps, 3.1 at 16
#endif
static inline int16_t db25d_line_out_db10(unsigned step, unsigned steps, int top_db)
{
	int top = top_db * 10;
	int span = top - DB25D_LINE_OUT_FLOOR_DB10;
	if (span > DB25D_VOL_SPAN_DB10)
		span = DB25D_VOL_SPAN_DB10;
	if (step == 0 || steps < 2)
		return (int16_t)(steps < 2 && step != 0 ? top : DB25D_LINE_OUT_FLOOR_DB10);
	if (step > steps)
		step = steps;
	return (int16_t)(top - (span * (int)(steps - step) + (int)(steps - 1u) / 2) / (int)(steps - 1u));
}

// The same in whole dB, rounded to the nearest, for the register (hrc7000_dac_code)
static inline int db25d_line_out_db(unsigned step, unsigned steps, int top_db)
{
	int db10 = db25d_line_out_db10(step, steps, top_db);
	return db10 >= 0 ? (db10 + 5) / 10 : -((-db10 + 5) / 10);
}

#endif
