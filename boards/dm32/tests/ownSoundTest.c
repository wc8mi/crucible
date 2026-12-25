// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// What counts as the radio's own sound on the shared PTT line (dm32_amp_own_sound): a beep and the sidetone. Received
// audio, analog or decoded voice on the speaker PCM, and the broadcast receiver would keep a refused press held after
// its release
#include <stdio.h>
#include "platform.h"
#include "../radio_dm32.c"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#define USER_BCAST	0x04u	// the broadcast receiver (dm32.h dm32_amp_users)

static bool beep_on;

bool beep_on_speaker(void)
{
	return beep_on;
}

static bool own(uint8_t users, bool beep)
{
	amp_users = users;
	beep_on = beep;
	return dm32_amp_own_sound();
}

int main(void)
{
	// Received audio alone, however it reaches the speaker
	CHECK(!own(0, false));
	CHECK(!own(AMP_RADIO, false));
	CHECK(!own(AMP_PCM, false));		// decoded voice
	CHECK(!own(AMP_RADIO | AMP_PCM, false));
	CHECK(!own(USER_BCAST, false));

	// A beep, alone and over received audio; not before the speaker is routed for it
	CHECK(own(AMP_PCM, true));
	CHECK(own(AMP_PCM | AMP_RADIO, true));
	CHECK(!own(0, true));
	CHECK(!own(AMP_RADIO, true));

	// The transmitted tone's sidetone
	CHECK(own(AMP_SIDE, false));

	if (failures == 0) {
		printf("ownSoundTest: all passed\n");
	}
	return failures != 0;
}
