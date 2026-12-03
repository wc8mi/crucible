// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
#ifndef BOARD_VOLUME_H
#define BOARD_VOLUME_H
#include "radio/radio.h"	// RADIO_VOLUME_MAX
#include "modem/hrc7000/hrc7000.h"	// HRC7000_DAC_MIN_DB

// The volume curves' tops: if a step distorts, lower the top to the last clean level here (the curves and
// boards/dm36/tests/preflashTest.c follow). FM: the AF fine gain code at the top step (6 bits, at least
// BOARD_VOLUME_FM_LOW + RADIO_VOLUME_MAX - 1 so every step differs). Line out (DMR voice, beeps): the dB at the top step
#define BOARD_VOLUME_FM_LOW	0u
#define BOARD_VOLUME_FM_TOP	63u
#define BOARD_VOLUME_TOP_DB	12

// The speaker uses fine gain at DAC 1 for quiet low steps. APRS keeps the DAC curve its decoder was tuned on.
static inline uint16_t board_volume_fm(unsigned step, bool aprs)
{
	unsigned s = step > RADIO_VOLUME_MAX ? RADIO_VOLUME_MAX : step;
	unsigned index = s == 0 ? 0 : s - 1u;	// the amplifier gate mutes step 0
	if (aprs) {
		return (uint16_t)(0xB281u + index * 14u / (RADIO_VOLUME_MAX - 1u));
	}
	// Hold the DAC at 1 and advance the AF fine gain (bits 9:4) evenly from BOARD_VOLUME_FM_LOW to BOARD_VOLUME_FM_TOP,
	// two codes a step (three at one step). In the BK4819 register map the FD6818 follows, these bits are 0.5 dB per
	// code, so an even spread in code is an even rise in dB, about 1 dB a step. Not measured on the FD6818. Code 0 at
	// step 1 is the quietest level Dave picked by ear for quiet rooms (2026-12-03)
	const unsigned span = BOARD_VOLUME_FM_TOP - BOARD_VOLUME_FM_LOW;
	unsigned code = BOARD_VOLUME_FM_LOW + (index * span + (RADIO_VOLUME_MAX - 1u) / 2u) / (RADIO_VOLUME_MAX - 1u);
	return (uint16_t)(0xB001u | (code << 4));
}

// The line out (DMR voice, beeps) in dB for step 1..RADIO_VOLUME_MAX, one HR_C7000 DAC code (1 dB) or more a step so no
// two steps are the same. The top stays at +12 dB, the loudest measured without distortion. The 12 steps under it rise
// 1 dB each, from the step at 0 dB (the old default's loudness); the steps below that fall evenly to the DAC's floor,
// -31 dB, at step 1. Step 0 gives the floor; the amplifier gate mutes it
static inline int board_volume_db(unsigned step)
{
	const unsigned zero = RADIO_VOLUME_MAX - BOARD_VOLUME_TOP_DB;	// the step at 0 dB
	if (step == 0) {
		return HRC7000_DAC_MIN_DB;
	}
	if (step >= zero) {
		return (int)((step > RADIO_VOLUME_MAX ? RADIO_VOLUME_MAX : step) - zero);
	}
	// Rounded to the nearest dB, away from 0
	unsigned down = ((zero - step) * (unsigned)-HRC7000_DAC_MIN_DB * 2u + (zero - 1u)) / (2u * (zero - 1u));
	return -(int)down;
}
#endif
