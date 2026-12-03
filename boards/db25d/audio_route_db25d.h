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

#endif
