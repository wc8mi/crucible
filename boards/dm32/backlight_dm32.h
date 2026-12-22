// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV backlight level while transmitting (item 138). The set brightness is never changed: this is the level the
// PWM gets, so the set value is back the moment the transmission ends.
#ifndef BACKLIGHT_DM32_H
#define BACKLIGHT_DM32_H

#include <stdbool.h>
#include <stdint.h>

// The most the backlight may show while the radio transmits, in percent
#define DM32_BL_TX_MAX_PCT	10u

// The duty for the set brightness (0 = off, 100 = fully on): at most DM32_BL_TX_MAX_PCT while transmitting, a lower
// set value as it is (an off backlight stays off). Applies in every state, whatever Settings > Display > Keep
// brightness says: this board has no such override, and TX is the one exception to keeping the set level
static inline uint8_t dm32_bl_level(uint8_t set_pct, bool tx)
{
	if (tx && set_pct > DM32_BL_TX_MAX_PCT)
		return DM32_BL_TX_MAX_PCT;
	return set_pct;
}

#endif
