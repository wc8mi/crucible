// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Reference oscillator trim (ref_trim.h; docs/spec/radio-features.md 6.1)
#include "radio/ref_trim.h"
#if CONFIG_REF_TRIM

static volatile int16_t trim_ppb;	// UHF
static volatile int16_t trim_vhf_ppb;
static int16_t board_ppb;		// the trim the board has: 0 from its start
static volatile bool tuned_vhf;		// the band of the last tune (UHF until the first)
static bool rx_vhf;			// the band of the last receive tune

// Hand the board ppb unless it has it. True: it takes it at the next tune
static bool give(int16_t ppb)
{
	if (!ref_trim_available() || ppb == board_ppb) {
		return false;	// unchanged: no retune (the settings are applied at every start)
	}
	board_ppb = ppb;
	return board.radio->ref_trim(ppb);
}

bool radio_set_ref_trim(int32_t ppb)
{
	trim_ppb = ref_trim_clamp(ppb);
	return !tuned_vhf && give(trim_ppb);
}

bool radio_set_ref_trim_vhf(int32_t ppb)
{
	trim_vhf_ppb = ref_trim_clamp(ppb);
	return tuned_vhf && give(trim_vhf_ppb);
}

int16_t radio_ref_trim(void)
{
	return trim_ppb;
}

int16_t radio_ref_trim_vhf(void)
{
	return trim_vhf_ppb;
}

int16_t radio_ref_trim_board(void)
{
	return board_ppb;
}

void radio_ref_trim_tune(uint32_t hz, bool rx)
{
	bool vhf = ref_trim_vhf(hz);
	tuned_vhf = vhf;
	if (rx) {
		rx_vhf = vhf;
	}
	(void)give(vhf ? trim_vhf_ppb : trim_ppb);	// the tune that follows takes it
}

void radio_ref_trim_rx(void)
{
	tuned_vhf = rx_vhf;
	(void)give(rx_vhf ? trim_vhf_ppb : trim_ppb);
}
#endif
