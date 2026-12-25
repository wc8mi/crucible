// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The packed bitmap fonts (BOARD_FONT_PACKED, docs/spec/ui.md 5): unpacked, every glyph is the plain font's, byte for
// byte; with the block damaged in any way, every glyph still lies inside its cell and its own room, and text is the
// small font's shapes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// The unit itself, for its statics. The plain glyphs are here too: nothing in a radio's build refers to them
#include "../../core/ui/fonts.c"
#include "ui/gfx.h"

#undef spleen_6x12_bits
#undef spleen_8x16_bits
#undef spleen_12x24_bits

static int failed;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failed++; } } while (0)

static const struct {
	const font_t *f;
	const uint8_t *plain;
	uint32_t size;
} fonts[] = {
	{ &font_6x12, spleen_6x12_bits, sizeof(spleen_6x12_bits) },
	{ &font_8x16, spleen_8x16_bits, sizeof(spleen_8x16_bits) },
	{ &font_12x24, spleen_12x24_bits, sizeof(spleen_12x24_bits) },
};

static bool all_plain(void)
{
	bool same = true;
	for (unsigned i = 0; i < 3; i++)
		same = same && memcmp(fonts[i].f->bits, fonts[i].plain, fonts[i].size) == 0;
	return same;
}

// Every glyph is the 5x8 font's shape, inside the cell and inside the bytes the index gives it
static bool all_stand_in(void)
{
	bool good = true;
	for (unsigned i = 0; i < 3; i++) {
		const font_t *f = fonts[i].f;
		unsigned bytes = (f->w + 7u) / 8u;
		for (unsigned c = 0; c < 256u; c++) {
			int top, rows, top5, rows5;
			const uint8_t *g = font_glyph(f, (uint8_t)c, &top, &rows);
			const uint8_t *g5 = font_glyph(&font_5x8, (uint8_t)c, &top5, &rows5);
			if (g == NULL)
				continue;
			good = good && g + (unsigned)rows * bytes <= unpacked + sizeof(unpacked) && top + rows <= f->h;
			if (g5 == NULL)
				continue;
			good = good && rows <= rows5;
			for (int r = 0; r < rows; r++)
				good = good && g[(unsigned)r * bytes] == g5[r] && (bytes == 1u || g[(unsigned)r * bytes + 1u] == 0);
			// Letters and digits keep every row, so they can be read
			if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z'))
				good = good && rows == rows5;
		}
	}
	return good;
}

static void d_flush(const void *fb, const uint16_t *pal, uint16_t y0, uint16_t y1)
{
	(void)fb, (void)pal, (void)y0, (void)y1;
}

int main(void)
{
	static const hal_display_t disp = { .width = 160, .height = 128, .bpp = 4, .flush_indexed = d_flush };
	static uint8_t bad[sizeof(spleen_packed)];
	const uint32_t n = sizeof(spleen_packed);
	unsigned stood_in = 0;

	CHECK(fonts[0].size + fonts[1].size + fonts[2].size == sizeof(unpacked));
	CHECK(gfx_init(&disp));	// nothing else unpacks them: the splash and every screen come after this
	CHECK(all_plain());
	CHECK(gfx_init(&disp));	// the splash and the UI task both start the graphics
	CHECK(all_plain());

	// Nothing left over from the good unpack may hide a failure, so the RAM starts as junk each time
	for (uint32_t cut = 0; cut < n; cut += 97u) {	// the block ends early
		memset(unpacked, 0xA5, sizeof(unpacked));
		unpack_or_stand_in(spleen_packed, cut);
		CHECK(all_stand_in());
	}
	for (uint32_t i = 0; i < n * 8u; i++) {		// each bit of the block, wrong
		memcpy(bad, spleen_packed, n);
		bad[i / 8u] ^= (uint8_t)(1u << (i % 8u));
		memset(unpacked, 0xA5, sizeof(unpacked));
		unpack_or_stand_in(bad, n);
		if (all_plain())
			continue;	// a different match, the same bytes
		stood_in++;
		if (!all_stand_in()) {
			printf("FAIL: bit %u of the block\n", (unsigned)i);
			failed++;
			break;
		}
	}
	CHECK(stood_in > n * 7u);
	srand(1);
	for (unsigned k = 0; k < 2000u; k++) {		// a block of noise, of zeros, of FFh
		for (uint32_t i = 0; i < n; i++)
			bad[i] = k == 0 ? 0 : k == 1u ? 0xFFu : (uint8_t)(rand() >> 7);
		memset(unpacked, 0xA5, sizeof(unpacked));
		unpack_or_stand_in(bad, n);
		CHECK(all_stand_in());
	}
	memset(unpacked, 0xA5, sizeof(unpacked));
	unpack_or_stand_in(spleen_packed, n);
	CHECK(all_plain());
	printf("fontPackedTest: %u single-bit faults shown in the small font's shapes, %d failed\n", stood_in, failed);
	return failed != 0;
}
