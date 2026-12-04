// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit audio levels (tx_meter.h). One writer, the voice path's audio task; the view is one word, so a reader
// on another task never sees half an update.
#include "audio/tx_meter.h"

#include <stddef.h>

#include "audio/mic_auto.h"
#include "dsp/speech_meter.h"

#if CONFIG_RX_AGC
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static uint32_t mic_power, enc_power;	// averaged over speech blocks, as the RX AGC's levels are
static unsigned speech_blocks;
static uint8_t clipped;
static uint32_t view;	// mic dB | enc dB << 8 | clipped << 16 | valid << 24
// The raw mic's statistics: sums over the transmission (audio task), published field by field
#define MIC_LP_Q15	3860	// one pole at about 150 Hz: 1 - exp(-2 pi 150 / 8000)
static int64_t mic_sum;
static uint64_t ac_sum, low_sum, diff_sum, join_sum;
static uint32_t mic_count, join_count;
static int32_t dc_q8, lp_q8, prev_ac;
static bool mic_primed;
static uint32_t pub_blocks;
static int16_t pub_mean, pub_low, pub_high, pub_join;

static int16_t ratio_db10(uint64_t num, uint32_t num_n, uint64_t den, uint32_t den_n)
{
	uint32_t a = (uint32_t)(num / (num_n ? num_n : 1u)), b = (uint32_t)(den / (den_n ? den_n : 1u));
	if (b == 0)
		return 0;
	return (int16_t)(((int32_t)speech_level_q8(a ? a : 1u) - speech_level_q8(b)) * 10 / 256);
}

static void mic_stats(const int16_t *mic, unsigned n)
{
	if (!mic_primed) {
		int32_t s = 0;
		for (unsigned i = 0; i < n; i++)
			s += mic[i];
		dc_q8 = s / (int32_t)n * 256;
		lp_q8 = 0;
		prev_ac = mic[0] - dc_q8 / 256;
		mic_primed = true;
	}
	for (unsigned i = 0; i < n; i++) {
		int32_t x = mic[i];
		mic_sum += x;
		dc_q8 += (x * 256 - dc_q8) / 256;	// about 5 Hz: the mean taken out, as dsp/dc_block.h
		int32_t ac = x - dc_q8 / 256;
		lp_q8 += (int32_t)(((int64_t)(ac * 256 - lp_q8) * MIC_LP_Q15) >> 15);
		int32_t lp = lp_q8 / 256, d = ac - prev_ac;
		ac_sum += (uint64_t)((int64_t)ac * ac);
		low_sum += (uint64_t)((int64_t)lp * lp);
		diff_sum += (uint64_t)((int64_t)d * d);
		if (i == 0 || i == n / 2) {
			join_sum += (uint64_t)((int64_t)d * d);
			join_count++;
		}
		prev_ac = ac;
	}
	mic_count += n;
	STORE(pub_blocks, LOAD(pub_blocks) + 1u);
	STORE(pub_mean, (int16_t)(mic_sum / (int64_t)mic_count));
	STORE(pub_low, ratio_db10(low_sum, mic_count, ac_sum, mic_count));
	STORE(pub_high, ratio_db10(diff_sum, mic_count, ac_sum, mic_count));
	STORE(pub_join, ratio_db10(join_sum, join_count, diff_sum, mic_count));
}

void tx_meter_mic(tx_meter_mic_t *out)
{
	out->blocks = LOAD(pub_blocks);
	out->mean = LOAD(pub_mean);
	out->low_db10 = LOAD(pub_low);
	out->high_db10 = LOAD(pub_high);
	out->join_db10 = LOAD(pub_join);
}

static int8_t whole_db(uint32_t power)
{
	int16_t q8 = speech_level_q8(power);
	return (int8_t)(q8 >= 0 ? (q8 + 128) / 256 : (q8 - 128) / 256);
}

void tx_meter_begin(void)
{
	mic_auto_begin();	// Mic input Auto sees the same raw mic, from the same three voice paths
	mic_power = enc_power = 0;
	speech_blocks = 0;
	clipped = 0;
	STORE(view, 0u);
	mic_sum = 0;
	ac_sum = low_sum = diff_sum = join_sum = 0;
	mic_count = join_count = 0;
	mic_primed = false;
	STORE(pub_blocks, 0u);
	STORE(pub_mean, (int16_t)0);
	STORE(pub_low, (int16_t)0);
	STORE(pub_high, (int16_t)0);
	STORE(pub_join, (int16_t)0);
}

void tx_meter_block(const int16_t *mic, const int16_t *enc, unsigned n)
{
	if (mic == NULL || enc == NULL || n == 0)
		return;
	mic_stats(mic, n);
	mic_auto_block(mic, n);
	unsigned peak = 0;
	for (unsigned i = 0; i < n; i++) {
		unsigned a = (unsigned)(mic[i] < 0 ? -(int32_t)mic[i] : mic[i]);
		if (a > peak)
			peak = a;
	}
	if (peak >= TX_METER_CLIP && clipped < UINT8_MAX)
		clipped++;
	uint32_t mp = speech_power(mic, n, NULL);
	// Pauses don't pull the level down: only speech counts, as on receive
	if (speech_level_q8(mp) > SPEECH_FLOOR_Q8) {
		uint32_t ep = enc == mic ? mp : speech_power(enc, n, NULL);
		if (speech_blocks == 0) {
			mic_power = mp;
			enc_power = ep;
		} else {
			mic_power = speech_average(mic_power, mp, speech_blocks);
			enc_power = speech_average(enc_power, ep, speech_blocks);
		}
		if (speech_blocks < SPEECH_AVERAGE_BLOCKS)
			speech_blocks++;
	}
	uint32_t v = (uint32_t)clipped << 16;
	if (speech_blocks != 0)
		v |= (uint32_t)(uint8_t)whole_db(mic_power) | (uint32_t)(uint8_t)whole_db(enc_power) << 8 | 1u << 24;
	STORE(view, v);
}

void tx_meter_view(tx_meter_view_t *out)
{
	uint32_t v = LOAD(view);
	out->mic_dbfs = (int8_t)v;
	out->enc_dbfs = (int8_t)(v >> 8);
	out->clipped = (uint8_t)(v >> 16);
	out->valid = (v & (1u << 24)) != 0;
}
#endif
