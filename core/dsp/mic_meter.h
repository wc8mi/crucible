// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mic level tester's meter (Regula u96): what digital voice would send, measured without transmitting. One 20 ms
// block of raw mic PCM at a time; the caller adds the software gain the TX path would apply (dB, Q8). Clipping is counted
// on the raw samples (the rail is in the ADC); the level is measured after a DC block, as the TX paths remove DC before
// their leveler (a mic with a large offset would otherwise read loud). Table-free and RTOS-free: the host test drives it.
#ifndef RFOUNDRY_MIC_METER_H
#define RFOUNDRY_MIC_METER_H
#include <stdbool.h>
#include <stdint.h>
#include "dsp/dc_block.h"
#include "dsp/speech_meter.h"

// The verdict's bands, on the speech level after Mic gain (dBFS, speech blocks only). The digital leveler aims at -30
// dBFS and lifts speech by up to 24 dB (dsp/tx_level.h), so below -45 it needs over 15 dB and lifts room noise with
// it; speech peaks run 12 to 15 dB over its RMS level, so above -20 they reach the rail
#define MIC_METER_QUIET_DB	(-45)
#define MIC_METER_LOUD_DB	(-20)
#define MIC_METER_TARGET_DB	(-30)	// marked on the bar: the digital leveler's default target
#define MIC_METER_SPEECH_DB	(-55)	// a block at least this loud is speech, not room noise
#define MIC_METER_CLIP		32000	// a raw sample at or above this (either sign) is at the ADC's rail
#define MIC_METER_HOLD_BLOCKS	100u	// 2 s: the peak hold, and how long a clip keeps the verdict at Clipping
#define MIC_METER_TALK_BLOCKS	100u	// 2 s without speech: the verdict asks the user to talk

typedef enum {
	MIC_VERDICT_TALK = 0,	// no speech heard in the last 2 s
	MIC_VERDICT_QUIET,
	MIC_VERDICT_GOOD,
	MIC_VERDICT_LOUD,
	MIC_VERDICT_CLIP,
} mic_verdict_t;

typedef struct {
	dc_block_t dc;
	uint32_t speech_power;	// the speech level's mean square (speech blocks only)
	uint32_t speech_blocks;	// speech blocks averaged, saturating
	uint32_t clips;		// clipped samples since the start
	int16_t level_q8;	// the last block's level after gain, dBFS Q8
	int16_t peak_q8;	// the held peak after gain, dBFS Q8
	uint8_t peak_age;	// blocks since the held peak was set
	uint8_t clip_age;	// blocks since the last clip (MIC_METER_HOLD_BLOCKS: none in the hold)
	uint8_t quiet_age;	// blocks since the last speech block (MIC_METER_TALK_BLOCKS: none)
} mic_meter_t;

static inline void mic_meter_reset(mic_meter_t *m)
{
	dc_block_reset(&m->dc);
	m->speech_power = m->speech_blocks = m->clips = 0;
	m->level_q8 = m->peak_q8 = -96 * 256;
	m->peak_age = 0;
	m->clip_age = (uint8_t)MIC_METER_HOLD_BLOCKS;
	m->quiet_age = (uint8_t)MIC_METER_TALK_BLOCKS;
}

// 20 log10(peak / 32768), Q8, from one sample's magnitude (0..32768)
static inline int16_t mic_meter_peak_q8(uint32_t peak)
{
	return speech_level_q8(peak * peak);
}

static inline int16_t mic_meter_add_db(int16_t level_q8, int16_t gain_q8)
{
	int32_t v = (int32_t)level_q8 + gain_q8;
	return (int16_t)(v < -96 * 256 ? -96 * 256 : v > 24 * 256 ? 24 * 256 : v);
}

// One block of raw mic samples (n 1..160). gain_q8: the software gain the TX path adds after this point, in dB Q8
// (0 when the board applies Mic gain in hardware, so it is already in the samples)
static inline void mic_meter_block(mic_meter_t *m, const int16_t *raw, unsigned n, int16_t gain_q8)
{
	int16_t buf[160];
	if (n > 160u)
		n = 160u;
	bool clipped = false;
	for (unsigned i = 0; i < n; i++) {
		if (raw[i] >= MIC_METER_CLIP || raw[i] <= -MIC_METER_CLIP) {
			clipped = true;
			m->clips++;
		}
	}
	dc_block_process(&m->dc, raw, buf, n);
	uint32_t peak = 0;
	for (unsigned i = 0; i < n; i++) {
		uint32_t a = (uint32_t)(buf[i] < 0 ? -(int32_t)buf[i] : buf[i]);
		if (a > peak)
			peak = a;
	}
	uint32_t power = speech_power(buf, n, NULL);
	m->level_q8 = mic_meter_add_db(speech_level_q8(power), gain_q8);
	int16_t pk = mic_meter_add_db(mic_meter_peak_q8(peak), gain_q8);
	if (pk >= m->peak_q8 || m->peak_age >= MIC_METER_HOLD_BLOCKS) {
		m->peak_q8 = pk;
		m->peak_age = 0;
	} else {
		m->peak_age++;
	}
	m->clip_age = clipped ? 0 : (uint8_t)(m->clip_age < MIC_METER_HOLD_BLOCKS ? m->clip_age + 1 : m->clip_age);
	if (m->level_q8 >= MIC_METER_SPEECH_DB * 256) {
		m->speech_power = speech_average(m->speech_power, power, m->speech_blocks);
		if (m->speech_blocks < UINT32_MAX)
			m->speech_blocks++;
		m->quiet_age = 0;
	} else if (m->quiet_age < MIC_METER_TALK_BLOCKS) {
		m->quiet_age++;
	}
}

// The speech level after gain, dBFS Q8 (-96 dB before any speech)
static inline int16_t mic_meter_speech_q8(const mic_meter_t *m, int16_t gain_q8)
{
	return m->speech_blocks ? mic_meter_add_db(speech_level_q8(m->speech_power), gain_q8) : (int16_t)(-96 * 256);
}

static inline mic_verdict_t mic_meter_verdict(const mic_meter_t *m, int16_t gain_q8)
{
	if (m->clip_age < MIC_METER_HOLD_BLOCKS)
		return MIC_VERDICT_CLIP;
	if (m->quiet_age >= MIC_METER_TALK_BLOCKS || m->speech_blocks == 0)
		return MIC_VERDICT_TALK;
	int16_t s = mic_meter_speech_q8(m, gain_q8);
	return s < MIC_METER_QUIET_DB * 256 ? MIC_VERDICT_QUIET : s > MIC_METER_LOUD_DB * 256 ? MIC_VERDICT_LOUD
											      : MIC_VERDICT_GOOD;
}

#endif
