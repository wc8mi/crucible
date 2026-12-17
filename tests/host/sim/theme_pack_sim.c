// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// core/ui/theme_pack.h for the UI simulator: the themes held in memory, no flash (tests/host/themePackTest.c runs the
// real parser and area)
#include <string.h>
#include "config.h"
#include "ui/theme_pack.h"

static theme_pack_entry_t themes[THEME_PACK_MAX_THEMES];
static uint8_t count;
static uint32_t serial;

void sim_theme_pack_set(const theme_pack_entry_t *e, uint8_t n)
{
	count = n > THEME_PACK_MAX_THEMES ? THEME_PACK_MAX_THEMES : n;
	if (count != 0)
		memcpy(themes, e, count * sizeof themes[0]);
	theme_area_written();
}

void theme_pack_load(void) {}
uint8_t theme_pack_count(void) { return count; }
const theme_pack_entry_t *theme_pack_entry(uint8_t i) { return i < count ? &themes[i] : NULL; }
void theme_area_written(void) { serial++; }
uint32_t theme_area_serial(void) { return serial; }
