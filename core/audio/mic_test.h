// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mic level tester (Settings > Talk & listen > Mic test; docs/spec/radio-features.md 3.6): the board's PCM stream
// runs with the transmitter off and each mic block goes to the meter (dsp/mic_meter.h), so the user sets Mic gain by
// talking. It reads what digital voice would send: the vocoder's input before the TX leveler. FM's mic doesn't pass
// through the PCM stream, so FM isn't measured.
//
// Threading: start and stop in the radio task (they own hal_audio_t.start / stop, as the voice layers do); the block
// callback in the board's audio task; the gain and the view from any task. The view is published with a sequence
// counter, so a reader gets one block's values together.
#ifndef RFOUNDRY_MIC_TEST_H
#define RFOUNDRY_MIC_TEST_H

#include <stdbool.h>
#include <stdint.h>

#include "config.h"
#include "hal_audio.h"

typedef struct {
	bool running;		// the stream delivers mic blocks
	uint8_t verdict;	// mic_verdict_t
	int8_t level_db;	// the last block after gain, dBFS (-96 = silence)
	int8_t peak_db;		// the held peak after gain
	int8_t speech_db;	// the speech level after gain (-96 before any speech)
	int8_t gain_db;		// the software gain counted in (the TX path's, radio_mic_pcm_db)
	uint32_t clips;		// clipped mic samples since the tester opened
	uint32_t blocks;	// mic blocks measured
} mic_test_view_t;

#if CONFIG_MIC_TEST
// Start the stream with the tester's callback (radio task). False if the board has no stream or it didn't start
bool mic_test_start(const hal_audio_t *audio);
void mic_test_stop(void);
// The software gain the TX path adds after the mic (dB). hardware: the board's own gain changed in the samples, so the
// speech level starts again and follows the new gain at once
void mic_test_set_gain(int gain_db, bool hardware);
void mic_test_view(mic_test_view_t *out);
// Blocks the callback has seen (the radio task's stall check)
uint32_t mic_test_blocks(void);
#else
static inline bool mic_test_start(const hal_audio_t *audio) { (void)audio; return false; }
static inline void mic_test_stop(void) {}
static inline void mic_test_set_gain(int gain_db, bool hardware) { (void)gain_db; (void)hardware; }
static inline void mic_test_view(mic_test_view_t *out) { *out = (mic_test_view_t){ 0 }; }
static inline uint32_t mic_test_blocks(void) { return 0; }
#endif

#endif
