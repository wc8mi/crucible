// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The UI's fonts. The bitmaps are Spleen 2.1.0 by Frederic Cambus (BSD-2-Clause, see core/ui/fonts/spleen_*.inc and
// LICENSES/BSD-2-Clause.txt). CONFIG_FONT_AA replaces the sizes from 6x12 up with JetBrains Mono Bold, anti-aliased,
// for color panels (font.h), and CONFIG_FONT_BIG adds its 9x18 (OFL-1.1, core/ui/fonts/jbmono_*.inc and
// LICENSES/OFL-1.1.txt). Both converted by tools/fontconv.py. CONFIG_LANG_ZH adds a 16x16 CJK face from Noto Sans
// CJK SC 2.004 (OFL-1.1, core/ui/cjk_font_data.c and LICENSES/OFL-1.1.txt), which tools/cjkfont.py builds from the
// catalogs themselves.
#include "font.h"

#define FONT(var, n, N, bpp) \
	const font_t var = { N##_W, N##_H, N##_ASCENT, N##_MISSING, bpp, FONT_LATIN1 && N##_LATIN1, n##_bits, n##_index }

#include "fonts/spleen_5x8.inc"
FONT(font_5x8, spleen_5x8, SPLEEN_5X8, 1);

#if FONT_PACKED && CONFIG_FONT_AA && !defined(FONT_BOTH)
#error "BOARD_FONT_PACKED packs the bitmap fonts, which this build does not have (the Makefile leaves it off)"
#endif

#if CONFIG_FONT_AA
#include "fonts/jbmono_6x12.inc"
#include "fonts/jbmono_8x16.inc"
#include "fonts/jbmono_12x24.inc"
#if CONFIG_FONT_BIG
#include "fonts/jbmono_9x18.inc"
#endif
#if CONFIG_FONT_XL
#include "fonts/jbmono_16x32.inc"
#endif
#ifdef FONT_BOTH
bool font_aa_on = true;
#if CONFIG_FONT_BIG
bool font_big_on = true;
#endif
#define AA(n)	font_aa_##n
#else
#define AA(n)	font_##n
#endif
FONT(AA(6x12), jbmono_6x12, JBMONO_6X12, JBMONO_6X12_BPP);
FONT(AA(8x16), jbmono_8x16, JBMONO_8X16, JBMONO_8X16_BPP);
FONT(AA(12x24), jbmono_12x24, JBMONO_12X24, JBMONO_12X24_BPP);
#if CONFIG_FONT_BIG
FONT(AA(9x18), jbmono_9x18, JBMONO_9X18, JBMONO_9X18_BPP);
#endif
#if CONFIG_FONT_XL
FONT(AA(16x32), jbmono_16x32, JBMONO_16X32, JBMONO_16X32_BPP);
#endif
#endif

#if !CONFIG_FONT_AA || defined(FONT_BOTH)
#include "fonts/spleen_6x12.inc"
#include "fonts/spleen_8x16.inc"
#include "fonts/spleen_12x24.inc"
#if FONT_PACKED
// BOARD_FONT_PACKED: these sizes' glyphs are in flash as one LZ4 block (tools/fontpack.py) and in RAM once
// fonts_unpack ran. The index tables stay in flash, and the linker drops the plain glyphs
#include "cps/cps_lz4.h"
#include "fonts/spleen_packed.inc"
static uint8_t unpacked[SPLEEN_PACKED_SIZE];
#ifdef SPLEEN_PACKED_6X12
#define spleen_6x12_bits	(unpacked + SPLEEN_PACKED_6X12)
#endif
#ifdef SPLEEN_PACKED_8X16
#define spleen_8x16_bits	(unpacked + SPLEEN_PACKED_8X16)
#endif
#ifdef SPLEEN_PACKED_12X24
#define spleen_12x24_bits	(unpacked + SPLEEN_PACKED_12X24)
#endif
#endif
FONT(font_6x12, spleen_6x12, SPLEEN_6X12, 1);
FONT(font_8x16, spleen_8x16, SPLEEN_8X16, 1);
FONT(font_12x24, spleen_12x24, SPLEEN_12X24, 1);
#if CONFIG_FONT_XL
#include "fonts/spleen_16x32.inc"
FONT(font_16x32, spleen_16x32, SPLEEN_16X32, 1);
#endif
#endif

// Latin-1 0xA0..0xFF as plain ASCII, for a font or a build without those glyphs
static const char fold[] = " !cLoY|S ca<--r-o+23'uP.,1o>///?"
			     "AAAAAAACEEEEIIIIDNOOOOOxOUUUUYPs"
			     "aaaaaaaceeeeiiiidnooooo/ouuuuypy";

char font_fold(char c)
{
	return (uint8_t)c >= FONT_LATIN1_FIRST ? fold[(uint8_t)c - FONT_LATIN1_FIRST] : c;
}

const uint8_t *font_glyph(const font_t *f, uint8_t c, int *top, int *rows)
{
	unsigned slot;
	if (c >= 0x20 && c < 0x7F) {
		slot = c - 0x20u;
	} else if (c >= GLYPH_FIRST_EXTRA && c < GLYPH_FIRST_EXTRA + GLYPH_EXTRA_COUNT) {
		if (f->missing & (1u << (c - GLYPH_FIRST_EXTRA)))
			return NULL;
		slot = 95u + (c - GLYPH_FIRST_EXTRA);
	} else if (c >= FONT_LATIN1_FIRST && f->latin1) {
		slot = 95u + GLYPH_EXTRA_COUNT + (c - FONT_LATIN1_FIRST);
	} else if (c >= FONT_LATIN1_FIRST) {
		slot = (unsigned)fold[c - FONT_LATIN1_FIRST] - 0x20u;	// the letter without its accent
	} else {
		return NULL;
	}
	const uint8_t *g = f->bits + f->index[slot];
	*top = g[0];
	*rows = g[1];
	return g + 2;
}

#if FONT_PACKED
// Glyphs in all: every font has the same slots
#define SLOTS	(sizeof(spleen_6x12_index) / sizeof(spleen_6x12_index[0]))

static bool unpack(const uint8_t *in, uint32_t n)
{
	cps_lz4_dec_t d;
	cps_lz4_dec_init(&d, unpacked, sizeof(unpacked));
	if (!cps_lz4_dec_feed(&d, in, n) || !cps_lz4_dec_done(&d))
		return false;
	uint16_t a = 0xFFFFu, b = 0xFFFFu;
	for (uint32_t i = 0; i < sizeof(unpacked); i++) {
		a = (uint16_t)(a + unpacked[i]);
		b = (uint16_t)(b + a);
	}
	return ((uint32_t)b << 16 | a) == SPLEEN_PACKED_SUM;
}

// The 5x8 font's glyphs in the cells of a packed font, as many of their rows as the glyph has room for. font_5x8 is
// never packed, so this needs nothing from the block
static void stand_in(const font_t *f)
{
	if (f->bits < unpacked || f->bits >= unpacked + sizeof(unpacked))
		return;		// not packed
	uint8_t *bits = unpacked + (f->bits - unpacked);
	unsigned bytes = (f->w + 7u) / 8u;
	for (unsigned slot = 0; slot < SLOTS; slot++) {
		// The character of the slot (font_glyph the other way around). The small font may have no accented letters:
		// it gives the plain one
		unsigned c = slot < 95u ? 0x20u + slot : slot < 95u + GLYPH_EXTRA_COUNT ? GLYPH_FIRST_EXTRA + slot - 95u
			   : FONT_LATIN1_FIRST + slot - 95u - GLYPH_EXTRA_COUNT;
		int top = 0, rows = 0;
		const uint8_t *from = font_glyph(&font_5x8, (uint8_t)c, &top, &rows);
		uint8_t *to = bits + f->index[slot];
		// The last glyph's end is not in the index: it gets no rows
		unsigned room = slot + 1u < SLOTS ? (f->index[slot + 1u] - f->index[slot] - 2u) / bytes : 0;
		unsigned n = from == NULL ? 0 : (unsigned)rows < room ? (unsigned)rows : room;
		to[0] = (uint8_t)(f->ascent - font_5x8.ascent + top);	// on the same baseline
		to[1] = (uint8_t)n;
		for (unsigned i = 0; i < n * bytes; i++)
			to[2u + i] = i % bytes == 0 ? from[i / bytes] : 0;
	}
}

static void unpack_or_stand_in(const uint8_t *in, uint32_t n)
{
	if (unpack(in, n))
		return;
	// The block in flash is damaged. The radio still has to start, show readable text and take an update
	stand_in(&font_6x12);
	stand_in(&font_8x16);
	stand_in(&font_12x24);
}

void fonts_unpack(void)
{
	static bool done;
	if (!done)
		unpack_or_stand_in(spleen_packed, sizeof(spleen_packed));
	done = true;
}
#endif
