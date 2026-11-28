// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit audio levels (tx_meter.h). One writer, the voice path's audio task; the view is one word, so a reader
// on another task never sees half an update.
#include "audio/tx_meter.h"

#include <stddef.h>

#include "dsp/speech_meter.h"

#if CONFIG_RX_AGC
#define LOAD(x) __atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v) __atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

static uint32_t mic_power, enc_power;	// averaged over speech blocks, as the RX AGC's levels are
static unsigned speech_blocks;
static uint8_t clipped;
static uint32_t view;	// mic dB | enc dB << 8 | clipped << 16 | valid << 24

static int8_t whole_db(uint32_t power)
{
	int16_t q8 = speech_level_q8(power);
	return (int8_t)(q8 >= 0 ? (q8 + 128) / 256 : (q8 - 128) / 256);
}

void tx_meter_begin(void)
{
	mic_power = enc_power = 0;
	speech_blocks = 0;
	clipped = 0;
	STORE(view, 0u);
}

void tx_meter_block(const int16_t *mic, const int16_t *enc, unsigned n)
{
	if (mic == NULL || enc == NULL || n == 0)
		return;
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
