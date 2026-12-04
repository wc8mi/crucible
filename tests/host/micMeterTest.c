// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mic level tester's meter (core/dsp/mic_meter.h): DC removal before measuring, the verdict's bands, Mic gain's
// offset, the clip hold and count, the peak hold, and the call to talk after silence.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "dsp/mic_meter.h"

#define N	160

static unsigned checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

// A 200 Hz tone at an RMS level in dBFS, on a DC offset; phase runs on across blocks
static unsigned phase;
static void tone(int16_t *pcm, double dbfs, int dc)
{
	double a = 32768.0 * pow(10.0, dbfs / 20.0) * sqrt(2.0);
	for (unsigned i = 0; i < N; i++, phase++) {
		long v = lrint(a * sin(2 * M_PI * phase / 40.0)) + dc;
		pcm[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
	}
}

static void run(mic_meter_t *m, double dbfs, int dc, unsigned blocks, int16_t gain_q8)
{
	int16_t pcm[N];
	for (unsigned b = 0; b < blocks; b++) {
		tone(pcm, dbfs, dc);
		mic_meter_block(m, pcm, N, gain_q8);
	}
}

static int db(int16_t q8) { return (int)lrint(q8 / 256.0); }

// A mic with the large DC offset some radios have (about 1,180 counts) reads by its speech, not its offset
static void test_dc(void)
{
	mic_meter_t m;
	mic_meter_reset(&m);
	run(&m, -120, 1180, 50, 0);	// silence on the offset: no level, no speech
	CHECK(db(m.level_q8) < MIC_METER_SPEECH_DB);
	CHECK(m.speech_blocks == 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_TALK);
	run(&m, -30, 1180, 100, 0);
	CHECK(abs(db(mic_meter_speech_q8(&m, 0)) + 30) <= 1);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_GOOD);
	CHECK(m.clips == 0);
}

static void test_bands(void)
{
	static const struct { double dbfs; mic_verdict_t v; } cases[] = {
		{ -50, MIC_VERDICT_QUIET }, { -40, MIC_VERDICT_GOOD }, { -30, MIC_VERDICT_GOOD },
		{ -23, MIC_VERDICT_GOOD }, { -17, MIC_VERDICT_LOUD },
	};
	for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
		mic_meter_t m;
		mic_meter_reset(&m);
		run(&m, cases[i].dbfs, 0, 150, 0);
		CHECK(abs(db(mic_meter_speech_q8(&m, 0)) - (int)cases[i].dbfs) <= 1);
		CHECK(mic_meter_verdict(&m, 0) == cases[i].v);
	}
}

// Mic gain the TX path adds in software moves the reading and the verdict with it, without a new measurement
static void test_gain(void)
{
	mic_meter_t m;
	mic_meter_reset(&m);
	run(&m, -40, 0, 150, 10 * 256);
	CHECK(abs(db(m.level_q8) + 30) <= 1);
	CHECK(mic_meter_verdict(&m, 10 * 256) == MIC_VERDICT_GOOD);
	CHECK(mic_meter_verdict(&m, -10 * 256) == MIC_VERDICT_QUIET);
	CHECK(mic_meter_verdict(&m, 25 * 256) == MIC_VERDICT_LOUD);
}

// One sample on the rail holds Clipping for 2 s, and the count keeps every clipped sample
static void test_clip(void)
{
	mic_meter_t m;
	mic_meter_reset(&m);
	run(&m, -30, 0, 50, 0);
	int16_t pcm[N];
	tone(pcm, -30, 0);
	pcm[7] = 32767;
	pcm[90] = -32768;
	mic_meter_block(&m, pcm, N, 0);
	CHECK(m.clips == 2);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_CLIP);
	run(&m, -30, 0, MIC_METER_HOLD_BLOCKS - 1, 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_CLIP);
	run(&m, -30, 0, 1, 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_GOOD);
	CHECK(m.clips == 2);
	// The rail counts on the raw samples: a DC offset that pushes peaks there is clipping, though the level is fine
	mic_meter_reset(&m);
	run(&m, -12, 22000, 5, 0);
	CHECK(m.clips > 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_CLIP);
}

// The peak holds 2 s, then follows the signal down
static void test_peak(void)
{
	mic_meter_t m;
	mic_meter_reset(&m);
	run(&m, -10, 0, 1, 0);	// the hold runs from the loudest block
	int16_t loud = m.peak_q8;
	CHECK(abs(db(loud) + 7) <= 1);	// a sine's peak is 3 dB over its RMS
	run(&m, -40, 0, MIC_METER_HOLD_BLOCKS - 1, 0);
	CHECK(m.peak_q8 == loud);
	run(&m, -40, 0, 2, 0);
	CHECK(abs(db(m.peak_q8) + 37) <= 1);
}

// 2 s without speech asks the user to talk again; the averaged level is kept for the next words
static void test_talk(void)
{
	mic_meter_t m;
	mic_meter_reset(&m);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_TALK);
	run(&m, -30, 0, 100, 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_GOOD);
	run(&m, -70, 0, MIC_METER_TALK_BLOCKS - 1, 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_GOOD);	// a pause between words
	run(&m, -70, 0, 1, 0);
	CHECK(mic_meter_verdict(&m, 0) == MIC_VERDICT_TALK);
	CHECK(abs(db(mic_meter_speech_q8(&m, 0)) + 30) <= 1);
}

int main(void)
{
	test_dc();
	test_bands();
	test_gain();
	test_clip();
	test_peak();
	test_talk();
	printf("micMeterTest: %u checks, %u failures\n", checks, failures);
	return failures != 0;
}
