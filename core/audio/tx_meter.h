// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit audio levels for the call screen (docs/spec/radio-features.md 3.6): the mic before the TX leveler and the
// encoder's input after it, as speech levels in dBFS, and the mic blocks that reached the ADC's rail. Each digital
// voice path (AMBE, IMBE, Codec 2) feeds it one block at a time from its audio task; any task reads the view.
#ifndef RFOUNDRY_TX_METER_H
#define RFOUNDRY_TX_METER_H

#include <stdbool.h>
#include <stdint.h>

#include "config.h"

// A mic sample at or above this is taken as clipped: the ADC's rail, give or take its last bits
#define TX_METER_CLIP 32000u

typedef struct {
	int8_t mic_dbfs;	// speech level before the leveler (dB re 32768 rms)
	int8_t enc_dbfs;	// the encoder's input, after it
	uint8_t clipped;	// mic blocks clipped in this transmission (255 = that many or more)
	bool valid;		// speech heard since the transmission started
} tx_meter_view_t;

#if CONFIG_RX_AGC	// shown on the RX audio levels setting, which this switch brings (core/audio is built with it)
// A transmission starts: levels and the clip count start again
void tx_meter_begin(void);
// One block: mic as captured, enc what the encoder gets (may be the same buffer when nothing scales it)
void tx_meter_block(const int16_t *mic, const int16_t *enc, unsigned n);
void tx_meter_view(tx_meter_view_t *out);
#else
static inline void tx_meter_begin(void) {}
static inline void tx_meter_block(const int16_t *mic, const int16_t *enc, unsigned n) { (void)mic; (void)enc; (void)n; }
static inline void tx_meter_view(tx_meter_view_t *out) { *out = (tx_meter_view_t){ 0, 0, 0, false }; }
#endif

#endif
