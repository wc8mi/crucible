// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// MD-9600 speaker routing (boards/md9600/speaker_md9600.h, docs/spec/hardware-md9600.md 6.1): every combination of
// the FM squelch, PCM, DMR mode, band, the amplifier held warm and a transmission; and AF_SW's duty with click
// suppression on and off
#include <stdio.h>
#include "speaker_md9600.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

int main(void)
{
	for (int i = 0; i < 64; i++) {
		bool fm = i & 1, pcm = i & 2, dmr = i & 4, vhf = i & 8, warm = i & 16, tx = i & 32;
		md9600_speaker_t s = md9600_speaker_lines(fm, pcm, dmr, vhf, warm, tx);
		// The band line always follows the receiver
		CHECK(s.af_vhf == vhf);
		// The codec drives the line out exactly while PCM plays
		CHECK(s.codec_out == pcm);
		// FM audio only for an open squelch in FM with no PCM playing: never mixed with a beep or DMR voice
		CHECK(s.fm_pass == (fm && !pcm && !dmr));
		// The amplifier is on exactly when something plays or it is held warm outside a transmission; warm lets no
		// source through
		CHECK(s.af_mute == !(s.fm_pass || pcm || (warm && !tx)));
	}
	// The cases by name
	md9600_speaker_t s = md9600_speaker_lines(false, false, false, false, false, false);
	CHECK(s.af_mute && !s.fm_pass && !s.codec_out);			// idle: muted
	s = md9600_speaker_lines(true, false, false, true, false, false);
	CHECK(!s.af_mute && s.fm_pass && !s.codec_out && s.af_vhf);	// FM receive on VHF
	s = md9600_speaker_lines(true, true, false, false, false, false);
	CHECK(!s.af_mute && !s.fm_pass && s.codec_out);			// a beep over FM: FM held back
	s = md9600_speaker_lines(true, false, true, false, false, false);
	CHECK(s.af_mute && !s.fm_pass);					// DMR: the squelch alone plays nothing
	s = md9600_speaker_lines(false, true, true, false, false, false);
	CHECK(!s.af_mute && !s.fm_pass && s.codec_out);			// DMR voice
	s = md9600_speaker_lines(false, false, false, false, true, false);
	CHECK(!s.af_mute && !s.fm_pass && !s.codec_out);		// held warm: amplifier on, nothing through
	s = md9600_speaker_lines(true, false, true, false, true, false);
	CHECK(!s.af_mute && !s.fm_pass);					// warm in DMR: still no FM noise
	// Transmitting: the hang alone leaves the amplifier muted (no "motorboat" from the PA's pulses); a beep still plays
	s = md9600_speaker_lines(false, false, true, false, true, true);
	CHECK(s.af_mute && !s.fm_pass && !s.codec_out);			// warm + DMR TX: muted
	s = md9600_speaker_lines(false, false, false, true, true, true);
	CHECK(s.af_mute);							// warm + FM TX: muted
	s = md9600_speaker_lines(false, true, true, false, true, true);
	CHECK(!s.af_mute && s.codec_out);					// a beep (talk permit) during TX: on
	s = md9600_speaker_lines(false, false, true, false, true, false);
	CHECK(!s.af_mute);							// after TX the hang holds it on again

	// AF_SW's duty (click suppression, hardware-md9600.md 6.1): 0 whenever the amplifier plays, whatever the setting;
	// muted, the partial duty with suppression on and fully off without it
	for (int i = 0; i < 128; i++) {
		bool fm = i & 1, pcm = i & 2, dmr = i & 4, vhf = i & 8, warm = i & 16, sup = i & 32, tx = i & 64;
		md9600_speaker_t m = md9600_speaker_lines(fm, pcm, dmr, vhf, warm, tx);
		uint8_t d = md9600_af_mute_duty(m.af_mute, sup);
		CHECK(m.af_mute ? d == (sup ? MD9600_AF_PARTIAL_PCT : 100u) : d == 0);
	}
	CHECK(MD9600_AF_PARTIAL_PCT > 0 && MD9600_AF_PARTIAL_PCT < 100);	// part way: never playing, never fully off
	CHECK(md9600_af_mute_duty(false, true) == 0 && md9600_af_mute_duty(false, false) == 0);
	CHECK(md9600_af_mute_duty(true, true) == 30u && md9600_af_mute_duty(true, false) == 100u);
	// The key-up's mute (warm, then transmitting) takes the partial duty like any mute: no click at PTT
	CHECK(md9600_af_mute_duty(md9600_speaker_lines(false, false, true, false, true, true).af_mute, true) ==
	      MD9600_AF_PARTIAL_PCT);

	printf("md9600AudioTest: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
	return failures ? 1 : 0;
}
