// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// MD-9600 speaker routing as pin levels (docs/spec/hardware-md9600.md 6.1). Two sources reach the volume control and
// the amplifier: FM audio from the band's IF chip (U_V_AF_SW picks the band, FM_MUTE high lets it through) and the
// HR_C6000's line out (DMR voice, beeps, prompts), which is always connected. The amplifier mute is AF_SW. PCM wins
// over FM: while it plays FM is held back, so a beep or a DMR call is never mixed with the discriminator's noise. Warm
// keeps the amplifier on with neither source let through (it takes about 60 ms to sound after an unmute), but not
// while the radio transmits: an amplifier on with no source amplifies what reaches its input, and at 25-40 W the PA's
// current pulses (DMR's 17 Hz TDMA) come through the supply and ground as a "motorboat" buzz. A sound during a
// transmission (a beep) still unmutes it through pcm, behind the core's lead-in (speaker_lead_ms). Pure, so the host
// test (boards/md9600/tests/md9600AudioTest.c) checks every case.
#ifndef SPEAKER_MD9600_H
#define SPEAKER_MD9600_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	bool af_mute;		// PB6 AF_SW: high = amplifier muted
	bool fm_pass;		// PE7 FM_MUTE: high = FM audio to the volume control
	bool af_vhf;		// PC13 U_V_AF_SW: high = the VHF IF chip's audio
	bool codec_out;		// the HR_C6000 codec DAC to its line out
} md9600_speaker_t;

// fm: the core's FM squelch is open. pcm: PCM is playing. dmr: the radio is in DMR, where the IF chip's audio is never
// wanted. vhf: the receiver is on the VHF band. warm: the amplifier held on for a sound that may follow. tx: the radio
// transmits, in any mode: warm then holds nothing on
static inline md9600_speaker_t md9600_speaker_lines(bool fm, bool pcm, bool dmr, bool vhf, bool warm, bool tx)
{
	md9600_speaker_t s;
	bool fm_on = fm && !dmr && !pcm;
	s.af_mute = !(fm_on || pcm || (warm && !tx));
	s.fm_pass = fm_on;
	s.af_vhf = vhf;
	s.codec_out = pcm;
	return s;
}

// Click suppression (hardware-md9600.md 6.1): AF_SW is PWM, and a mute holds the amplifier part way off at this duty
// rather than switching it fully off, so it never clicks off and back on. Another firmware's figure for this radio
#define MD9600_AF_PARTIAL_PCT	30u

// AF_SW's duty, percent, for a speaker state: 0 while the amplifier plays; muted, the partial duty with click
// suppression on, else 100 (fully off, as the plain GPIO)
static inline uint8_t md9600_af_mute_duty(bool af_mute, bool suppress)
{
	if (!af_mute) {
		return 0;
	}
	return suppress ? MD9600_AF_PARTIAL_PCT : 100u;
}

#endif
