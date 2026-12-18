// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 RadioFoundry Theme Pack contributors
// Copyright (c) 2026 David Behnke
// Theme packs (docs/spec/theme-packs.md): up to ten color palettes, data only, in the board's theme area. The file
// format is RadioFoundry pull request #1221's. The area is read and written over the fast codeplug protocol
// (cps-fast.md 3.7, area 2)
#ifndef UI_THEME_PACK_H
#define UI_THEME_PACK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define THEME_PACK_MAX_THEMES	10u
#define THEME_PACK_NAME_LEN	24u	// with the NUL
#define THEME_PACK_COLOR_COUNT	18u
#define THEME_PACK_HEADER_SIZE	20u
#define THEME_PACK_ENTRY_SIZE	60u

typedef struct {
	char name[THEME_PACK_NAME_LEN];
	uint16_t colors[THEME_PACK_COLOR_COUNT];	// RGB565, the order of ui_colors_t
} theme_pack_entry_t;

// Is a pack image of len bytes (a block: the pack, then padding) a whole, good pack?
bool theme_pack_check(const uint8_t *buf, uint32_t len);
// Read and check the stored pack; a missing or bad one leaves no themes. The UI task only
void theme_pack_load(void);
uint8_t theme_pack_count(void);
const theme_pack_entry_t *theme_pack_entry(uint8_t index);	// NULL past the count

// The area was written (the host link task): the UI task loads it again when the serial changes
void theme_area_written(void);
uint32_t theme_area_serial(void);

#endif
