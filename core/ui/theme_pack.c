// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 RadioFoundry Theme Pack contributors
// Copyright (c) 2026 David Behnke
// Theme packs (theme_pack.h). Parsing and checks from RadioFoundry pull request #1221
#include <string.h>
#include "config.h"
#include "theme_pack.h"
#include "board.h"
#include "storage/storage.h"

#if CONFIG_THEME_PACKS

#define PACK_VERSION	1u

static theme_pack_entry_t themes[THEME_PACK_MAX_THEMES];
static uint8_t theme_count;
static volatile uint32_t serial;	// one writer, the host link task

typedef bool (*pack_read_t)(const void *ctx, uint32_t off, void *dst, uint32_t len);

static uint16_t get16(const uint8_t *p)
{
	return (uint16_t)(p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool utf8_name(const uint8_t *s, unsigned n)
{
	for (unsigned i = 0; i < n;) {
		uint8_t c = s[i++];
		if (c >= 0x20u && c <= 0x7Eu)
			continue;
		if (c < 0xC2u || c > 0xF4u)
			return false;
		unsigned need = c < 0xE0u ? 1u : c < 0xF0u ? 2u : 3u;
		if (i + need > n)
			return false;
		uint8_t first = s[i];
		if ((c == 0xE0u && first < 0xA0u) || (c == 0xEDu && first >= 0xA0u) || (c == 0xF0u && first < 0x90u) ||
		    (c == 0xF4u && first >= 0x90u))
			return false;
		for (unsigned j = 0; j < need; j++) {
			if ((s[i + j] & 0xC0u) != 0x80u)
				return false;
		}
		i += need;
	}
	return true;
}

static bool entry_ok(const uint8_t *e)
{
	unsigned n = e[0];
	if (n == 0u || n >= THEME_PACK_NAME_LEN || !utf8_name(&e[1], n))
		return false;
	for (unsigned j = n; j < THEME_PACK_NAME_LEN - 1u; j++) {
		if (e[1u + j] != 0u)
			return false;
	}
	return true;
}

// The number of themes of a good pack in size bytes, 0 for anything else; into: the themes, or NULL to check only
static unsigned parse(pack_read_t read, const void *ctx, uint32_t size, theme_pack_entry_t *into)
{
	uint8_t h[THEME_PACK_HEADER_SIZE], e[THEME_PACK_ENTRY_SIZE];
	if (size < sizeof h || !read(ctx, 0, h, sizeof h) || memcmp(h, "RFTP", 4) != 0 || get16(&h[4]) != PACK_VERSION ||
	    get16(&h[6]) != THEME_PACK_HEADER_SIZE || get16(&h[14]) != 0u)
		return 0;
	uint32_t len = get32(&h[8]);
	unsigned count = get16(&h[12]);
	if (count == 0u || count > THEME_PACK_MAX_THEMES || len != count * THEME_PACK_ENTRY_SIZE ||
	    len > size - sizeof h)
		return 0;
	uint32_t crc = 0;
	for (unsigned i = 0; i < count; i++) {
		if (!read(ctx, sizeof h + i * THEME_PACK_ENTRY_SIZE, e, sizeof e) || !entry_ok(e))
			return 0;
		crc = storage_crc32(crc, e, sizeof e);
		if (into != NULL) {
			memcpy(into[i].name, &e[1], THEME_PACK_NAME_LEN - 1u);
			into[i].name[THEME_PACK_NAME_LEN - 1u] = '\0';
			for (unsigned j = 0; j < THEME_PACK_COLOR_COUNT; j++)
				into[i].colors[j] = get16(&e[THEME_PACK_NAME_LEN + 2u * j]);
		}
	}
	return crc == get32(&h[16]) ? count : 0u;
}

static bool mem_read(const void *ctx, uint32_t off, void *dst, uint32_t len)
{
	memcpy(dst, (const uint8_t *)ctx + off, len);
	return true;
}

static bool area_read(const void *ctx, uint32_t off, void *dst, uint32_t len)
{
	return board.flash->read(*(const uint32_t *)ctx + off, dst, len);
}

bool theme_pack_check(const uint8_t *buf, uint32_t len)
{
	return parse(mem_read, buf, len, NULL) != 0u;
}

void theme_pack_load(void)
{
	uint32_t size = storage_theme_size();
	theme_count = 0;
	if (size == 0u)
		return;
	uint32_t addr = board.flash->map->theme_addr;
	storage_lock();
	theme_count = (uint8_t)parse(area_read, &addr, size, themes);
	storage_unlock();
}

uint8_t theme_pack_count(void)
{
	return theme_count;
}

const theme_pack_entry_t *theme_pack_entry(uint8_t index)
{
	return index < theme_count ? &themes[index] : NULL;
}

void theme_area_written(void)
{
	serial++;
}

uint32_t theme_area_serial(void)
{
	return serial;
}

#endif
