// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mic level tester's stream (mic_test.h). One writer, the audio task's callback; readers take the view under its
// sequence counter.
#include "audio/mic_test.h"

#if CONFIG_MIC_TEST
#include <string.h>

#include "dsp/mic_meter.h"
#if CONFIG_BEEP
#include "radio/beep.h"
#endif

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static const hal_audio_t *aud;
static bool streaming;		// the radio task's
static mic_meter_t meter;	// the audio task's while streaming
static bool cb_speaker;		// the audio task's: the speaker routed to the stream for a beep
static int16_t gain_q8;		// mic_test_set_gain: any task writes, the callback reads
static uint8_t restart_req, restart_seen;	// a new hardware gain: the callback restarts the speech level

static uint32_t seq;		// odd while the callback writes the view
static mic_test_view_t view;
static uint32_t cb_blocks;

static void publish(void)
{
	STORE(seq, seq + 1u);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	int16_t g = LOAD(gain_q8);
	view.running = true;
	view.verdict = (uint8_t)mic_meter_verdict(&meter, g);
	view.level_db = (int8_t)(meter.level_q8 / 256);
	view.peak_db = (int8_t)(meter.peak_q8 / 256);
	view.speech_db = (int8_t)(mic_meter_speech_q8(&meter, g) / 256);
	view.gain_db = (int8_t)(g / 256);
	view.clips = meter.clips;
	view.blocks = cb_blocks;
	__atomic_thread_fence(__ATOMIC_RELEASE);
	STORE(seq, seq + 1u);
}

#if CONFIG_BEEP
// The speaker carries only beeps here
static void speaker(bool on)
{
	if (cb_speaker != on) {
		cb_speaker = on;
		if (aud->speaker_pcm != NULL)
			aud->speaker_pcm(on);
	}
}
#endif

static void block(const int16_t *mic, int16_t *spk, void *ctx)
{
	(void)ctx;
	uint8_t r = LOAD(restart_req);
	if (r != restart_seen) {
		restart_seen = r;
		meter.speech_power = 0;
		meter.speech_blocks = 0;
	}
#if CONFIG_BEEP
	// A key beep reaches the mic from the speaker next to it: those blocks would read as speech, or as a clip
	if (!beep_mic_echo())
#endif
		mic_meter_block(&meter, mic, AUDIO_BLOCK_SAMPLES, LOAD(gain_q8));
	memset(spk, 0, AUDIO_BLOCK_SAMPLES * sizeof spk[0]);
#if CONFIG_BEEP
	speaker(beep_mix(spk));
#endif
	STORE(cb_blocks, cb_blocks + 1u);
	publish();
}

bool mic_test_start(const hal_audio_t *audio)
{
	if (streaming)
		return true;
	aud = audio;
	if (aud == NULL || aud->start == NULL)
		return false;
	mic_meter_reset(&meter);
	memset(&view, 0, sizeof view);
	cb_blocks = 0;
	cb_speaker = false;
	restart_seen = LOAD(restart_req);
	streaming = aud->start(block, NULL);
	return streaming;
}

void mic_test_stop(void)
{
	if (!streaming)
		return;
	aud->stop();
	if (aud->speaker_pcm != NULL)
		aud->speaker_pcm(false);
	streaming = false;
	cb_speaker = false;
	STORE(seq, seq + 1u);
	view.running = false;
	STORE(seq, seq + 1u);
}

void mic_test_set_gain(int gain_db, bool hardware)
{
	gain_db = gain_db < -60 ? -60 : gain_db > 60 ? 60 : gain_db;
	STORE(gain_q8, (int16_t)(gain_db * 256));
	if (hardware)
		STORE(restart_req, (uint8_t)(LOAD(restart_req) + 1u));
}

void mic_test_view(mic_test_view_t *out)
{
	for (unsigned tries = 0; tries < 8u; tries++) {
		uint32_t s = LOAD(seq);
		if (s & 1u)
			continue;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		*out = view;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		if (LOAD(seq) == s)
			return;
	}
	*out = view;	// a writer at every try: a torn copy beats a stall in the UI
}

uint32_t mic_test_blocks(void)
{
	return LOAD(cb_blocks);
}
#endif
