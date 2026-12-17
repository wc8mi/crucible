// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A theme pack block for the host tests: n entries "Theme 1".. with colors 0x0100 * entry + color, padded with 0xFF
#include <stdio.h>
#include <string.h>
#include "storage/storage.h"

#define THEME_FIXTURE_NAME	21	// the first entry's first name character

static void theme_fixture(uint8_t *block, unsigned n)
{
	memset(block, 0xFF, 4096);
	uint8_t *p = block + 20;
	for (unsigned i = 0; i < n; i++, p += 60) {
		char name[24] = { 0 };
		snprintf(name, sizeof name, "Theme %u", i + 1u);
		memset(p, 0, 60);
		p[0] = (uint8_t)strlen(name);
		memcpy(p + 1, name, p[0]);
		for (unsigned c = 0; c < 18; c++) {
			p[24 + 2 * c] = (uint8_t)c;
			p[25 + 2 * c] = (uint8_t)i;
		}
	}
	uint32_t len = n * 60u, crc = storage_crc32(0, block + 20, len);
	uint8_t h[20] = { 'R', 'F', 'T', 'P', 1, 0, 20, 0, (uint8_t)len, (uint8_t)(len >> 8), 0, 0, (uint8_t)n, 0, 0, 0,
			  (uint8_t)crc, (uint8_t)(crc >> 8), (uint8_t)(crc >> 16), (uint8_t)(crc >> 24) };
	memcpy(block, h, sizeof h);
}
