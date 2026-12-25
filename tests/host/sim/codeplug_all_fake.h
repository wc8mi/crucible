// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// All channels (codeplug.h CODEPLUG_ZONE_ALL) for a test's fake codeplug: a used channel is one codeplug_channel
// reads. Include it once, after the test's codeplug_channel_count and codeplug_channel
#pragma once
#include "codeplug/codeplug.h"

uint16_t codeplug_all_count(void)
{
	channel_t ch;
	uint16_t n = 0;
	for (uint16_t k = 1; k <= codeplug_channel_count(); k++) {
		n = (uint16_t)(n + (cp_good(codeplug_channel(k, &ch)) ? 1u : 0u));
	}
	return n;
}

uint16_t codeplug_all_channel(uint16_t pos)
{
	channel_t ch;
	for (uint16_t k = 1; k <= codeplug_channel_count(); k++) {
		if (cp_good(codeplug_channel(k, &ch)) && pos-- == 0) {
			return k;
		}
	}
	return 0;
}

uint16_t codeplug_all_pos(uint16_t number)
{
	channel_t ch;
	uint16_t pos = 0;
	if (number < 1 || number > codeplug_channel_count() || !cp_good(codeplug_channel(number, &ch))) {
		return CODEPLUG_ALL_NONE;
	}
	for (uint16_t k = 1; k < number; k++) {
		pos = (uint16_t)(pos + (cp_good(codeplug_channel(k, &ch)) ? 1u : 0u));
	}
	return pos;
}

// Everything a fake codeplug has can be read, it has no other firmware's keyring and no save is left half done
cp_got_t codeplug_channels_known(void) { return cp_got(codeplug_channel_count()); }
cp_got_t codeplug_zones_known(void) { return cp_got(codeplug_zone_count()); }
cp_got_t codeplug_other_keyring(void) { return cp_got(0); }
bool codeplug_settled(void) { return true; }
