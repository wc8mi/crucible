// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Mic input Auto (mic_auto.h). One writer for the loop's state, the voice path's audio task; the step, the switch and
// the view's fields are each one word, so a reader on another task never sees half an update.
#include "audio/mic_auto.h"

#include <stddef.h>

#include "dsp/speech_meter.h"
#include "hal_radio.h"

#if CONFIG_MIC_AUTO
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static void (*apply_fn)(int8_t step);
static bool on;
static int8_t step;
static uint8_t step_db = 1;
// The loop (audio task)
static int16_t avg_q8;		// speech average, dBFS Q8 (log domain)
static bool seeded;
static uint32_t since_hot_ms = MIC_AUTO_PEAK_HOLD_MS;
static uint32_t since_down_ms = MIC_AUTO_PEAK_GAP_MS;
static uint32_t hot_ms;
static uint32_t low_ms, high_ms;	// speech time under / over the dead band since the latest change
// The view
static int8_t view_avg;
static bool view_have_avg;
static uint16_t clips, changes, fm_reads;

void mic_auto_set_apply(void (*apply)(int8_t step))
{
	apply_fn = apply;
}

static int8_t clamp_step(int v)
{
	return (int8_t)(v < HAL_MIC_INPUT_MIN ? HAL_MIC_INPUT_MIN : v > HAL_MIC_INPUT_MAX ? HAL_MIC_INPUT_MAX : v);
}

void mic_auto_config(bool auto_on, int8_t start, uint8_t db)
{
	STORE(step, clamp_step(start));
	STORE(step_db, (uint8_t)(db ? db : 1u));
	STORE(on, auto_on);
}

void mic_auto_begin(void)
{
	seeded = false;
	since_hot_ms = MIC_AUTO_PEAK_HOLD_MS;
	since_down_ms = MIC_AUTO_PEAK_GAP_MS;
	hot_ms = 0;
	low_ms = high_ms = 0;
}

// One step by d (+1 or -1): applied through the radio task, the timers start again
static void move(int d)
{
	int8_t s = LOAD(step), n = clamp_step(s + d);
	low_ms = high_ms = 0;
	if (n == s)
		return;
	STORE(step, n);
	if (seeded)	// the speech average follows the new gain at once, so one second's speech moves one step
		avg_q8 = (int16_t)(avg_q8 + (n - s) * (int32_t)LOAD(step_db) * 256);
	STORE(changes, (uint16_t)(LOAD(changes) + 1u));
	if (apply_fn != NULL)
		apply_fn(n);
}

// The loop on one measurement: ms of audio, its largest raw sample and its speech power (speech_power)
static void feed(uint32_t ms, uint16_t peak, uint32_t power)
{
	if (since_hot_ms < MIC_AUTO_PEAK_HOLD_MS)
		since_hot_ms += ms;
	if (since_down_ms < MIC_AUTO_PEAK_GAP_MS)
		since_down_ms += ms;
	bool clipped = peak >= MIC_AUTO_CLIP;
	if (clipped)
		STORE(clips, (uint16_t)(LOAD(clips) + 1u));
	if (peak < MIC_AUTO_PEAK)
		hot_ms = 0;
	else if (hot_ms < MIC_AUTO_PEAK_MS)
		hot_ms += ms;
	// React to actual clipping immediately. Leave headroom when quieter peaks persist across blocks.
	if (clipped || hot_ms >= MIC_AUTO_PEAK_MS) {
		if (since_down_ms >= MIC_AUTO_PEAK_GAP_MS) {
			move(-1);
			since_down_ms = 0;
		}
		since_hot_ms = 0;
		return;
	}
	int16_t lvl = speech_level_q8(power);
	if (lvl < MIC_AUTO_SPEECH_DB * 256)
		return;		// a pause moves nothing
	if (!seeded) {
		avg_q8 = lvl;
		seeded = true;
	} else {
		avg_q8 = (int16_t)(avg_q8 + ((int32_t)lvl - avg_q8) / (1 << MIC_AUTO_AVG_SHIFT));
	}
	STORE(view_avg, (int8_t)(avg_q8 / 256));
	STORE(view_have_avg, true);
	// Track: a dead band half a step and 2 dB either side of the target, so one step can't cross it
	int32_t w = ((int32_t)LOAD(step_db) * 128) + 2 * 256, target = MIC_AUTO_TARGET_DB * 256;
	if (avg_q8 < target - w) {
		high_ms = 0;
		low_ms += ms;
		if (low_ms >= MIC_AUTO_TRACK_MS && since_hot_ms >= MIC_AUTO_PEAK_HOLD_MS)
			move(+1);
	} else if (avg_q8 > target + w) {
		low_ms = 0;
		high_ms += ms;
		if (high_ms >= MIC_AUTO_TRACK_MS)
			move(-1);
	} else {
		low_ms = high_ms = 0;
	}
}

void mic_auto_block(const int16_t *mic, unsigned n)
{
	if (!LOAD(on) || mic == NULL || n == 0)
		return;
	uint16_t peak = 0;
	for (unsigned i = 0; i < n; i++) {
		uint16_t a = (uint16_t)(mic[i] < 0 ? -(int32_t)mic[i] : mic[i]);
		if (a > peak)
			peak = a;
	}
	feed(n / 8u, peak, speech_power(mic, n, NULL));	// 8 kHz
}

void mic_auto_level(uint32_t power, uint16_t peak, unsigned samples)
{
	if (!LOAD(on) || samples == 0)
		return;
	STORE(fm_reads, (uint16_t)(LOAD(fm_reads) + 1u));
	feed(samples / 8u, peak, power);
}

int8_t mic_auto_step(void)
{
	return LOAD(step);
}

bool mic_auto_on(void)
{
	return LOAD(on);
}

void mic_auto_view(mic_auto_view_t *out)
{
	out->on = LOAD(on);
	out->step = LOAD(step);
	out->avg_db = LOAD(view_avg);
	out->have_avg = LOAD(view_have_avg);
	out->clips = LOAD(clips);
	out->changes = LOAD(changes);
	out->fm_reads = LOAD(fm_reads);
}
#endif
