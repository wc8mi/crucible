// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The menu grid, see ui_grid.h
#include "ui/ui_grid.h"

#if CONFIG_MENU_GRID
#include <string.h>
#include "ui/gfx.h"
#include "fmt.h"

#define ICON_PX		24
// What fills an icon's closed areas, one shade for all: a 16-color display has no room for one each
#define ICON_FILL	(ui_theme_get() == UI_THEME_LIGHT ? RGB565(212, 216, 228) : RGB565(38, 44, 60))
#define MIN_WIDTH	150	// as the quick tiles: below it the menus stay lists

// An icon's color says what kind of thing is behind it: people and talking, what is on the air, places, the radio
// itself. Never the colors that mean something (TX, RX, warning), and never alone: the tile has a name
enum { HUE_PEOPLE, HUE_AIR, HUE_PLACE, HUE_RADIO, HUE_GOLD, HUE_MORE };

// The outline, and the areas closed inside it
static const struct {
	uint8_t hue;
	uint8_t line[ICON_PX * ICON_PX / 8], fill[ICON_PX * ICON_PX / 8];
} icons[MENU_ICON_COUNT] = {
#define ICON_SET	24
#include "ui/menu_icons.inc"
#undef ICON_SET
};
// The same at twice the size, drawn as such: for the large tiles
static const struct {
	uint8_t hue;
	uint8_t line[4 * ICON_PX * ICON_PX / 8], fill[4 * ICON_PX * ICON_PX / 8];
} icons_2x[MENU_ICON_COUNT] = {
#define ICON_SET	48
#include "ui/menu_icons.inc"
#undef ICON_SET
};

static bool grid_on = true;

void ui_grid_set(bool on) { grid_on = on; }
bool ui_grid_on(void) { return grid_on && gfx_width() >= MIN_WIDTH && gfx_bpp() != 1; }

static color_t icon_color(uint8_t hue)
{
	static const color_t dark[] = { RGB565(104, 176, 255), RGB565(72, 210, 210), RGB565(255, 136, 200),
					RGB565(184, 150, 255), RGB565(255, 208, 72) };
	static const color_t light[] = { RGB565(0, 88, 200), RGB565(0, 112, 112), RGB565(176, 0, 104), RGB565(104, 48, 200),
					 RGB565(144, 88, 0) };
	uint8_t theme = ui_theme_get();
	if (hue == HUE_MORE)
		return ui_col.dim;
	if (theme == UI_THEME_NIGHT || theme == UI_THEME_HIGH_CONTRAST)
		return ui_col.fg;	// nothing but red at night; nothing but black and white in high contrast
	return theme == UI_THEME_LIGHT ? light[hue] : dark[hue];
}

static void draw_bits(const uint8_t *bits, int size, int x, int y, color_t c)
{
	for (int r = 0; r < size; r++) {
		const uint8_t *b = &bits[r * (size / 8)];
		for (int px = 0; px < size; px++) {
			int from = px;
			while (px < size && (b[px / 8] & (0x80u >> (px % 8))) != 0)
				px++;
			if (px > from)
				gfx_fill(x + from, y + r, px - from, 1, c);
		}
	}
}

// filled: in two tones, the closed areas darker
static void draw_icon(uint8_t icon, int x, int y, int scale, color_t c, bool filled)
{
	if (filled)
		draw_bits(scale > 1 ? icons_2x[icon].fill : icons[icon].fill, scale * ICON_PX, x, y, ICON_FILL);
	draw_bits(scale > 1 ? icons_2x[icon].line : icons[icon].line, scale * ICON_PX, x, y, c);
}

static bool two_tones(void)
{
	return ui_theme_get() != UI_THEME_NIGHT && ui_theme_get() != UI_THEME_HIGH_CONTRAST;
}

color_t ui_icon_color(uint8_t icon) { return icon_color(icons[icon].hue); }
color_t ui_color_on(void) { return icon_color(HUE_AIR); }
color_t ui_color_temp(void) { return icon_color(HUE_GOLD); }
void ui_icon_draw(uint8_t icon, int x, int y, color_t c, bool filled)
{
	draw_icon(icon, x, y, 1, c, filled && two_tones());
}

// The name in two lines at the space that balances them best; false: it has none, or a line is too wide
static bool split(const font_t *f, const char *s, int width, char a[36], char b[36])
{
	int best = 0x7FFF;
	for (const char *p = strchr(s, ' '); p != NULL; p = strchr(p + 1, ' ')) {
		char l[36], r[36];
		size_t n = (size_t)(p - s);
		if (n >= sizeof l)
			break;
		memcpy(l, s, n);
		l[n] = 0;
		str_copy(r, sizeof r, p + 1);
		int lw = gfx_text_width(f, l), rw = gfx_text_width(f, r);
		int w = lw > rw ? lw : rw;
		if (w <= width && w < best) {
			best = w;
			memcpy(a, l, sizeof l);
			memcpy(b, r, sizeof r);
		}
	}
	return best != 0x7FFF;
}

static void draw_tile(const ui_item_t *it, bool focus, int x, int y, int w, int h)
{
	const ui_layout_t *L = &ui_layout;
	bool dim = (it->flags & UI_ITEM_DIM) != 0;
	color_t fg = focus ? ui_col.focus_fg : dim ? ui_col.line : ui_col.fg;
	color_t small = focus ? ui_col.focus_fg : dim ? ui_col.line : ui_col.dim;
	if (focus)
		gfx_fill(x, y, w, h, ui_col.focus);
	else
		gfx_rect(x, y, w, h, ui_col.line);

	// The name along the bottom, in the largest font that takes it, in two lines where it has to be, whole if at all
	// possible: a name cut short says little
	const font_t *fonts[] = { L->small, L->tiny, gfx_width() >= 220 ? &font_aa_6x12 : &font_6x12, &font_5x8 };
	const font_t *f = L->tiny;
	char one[36], two[36] = "";
	int text_w = w - 4, scale = h >= 2 * ICON_PX + 2 * L->tiny->h ? 2 : 1;
	bool placed = false;
	for (unsigned i = 0; i < sizeof fonts / sizeof fonts[0] && !placed; i++) {
		f = fonts[i];
		if (gfx_text_width(f, it->label) <= text_w) {
			str_copy(one, sizeof one, it->label);
			placed = i + 1u == sizeof fonts / sizeof fonts[0] || h >= scale * ICON_PX + f->h + 1;
		} else {
			placed = h >= scale * ICON_PX + 2 * f->h && split(f, it->label, text_w, one, two);
		}
	}
	if (!placed) {
		two[0] = 0;
		// Too long for a small tile: the first word when that fits ("Power"), else the start
		const char *sp = strchr(it->label, ' ');
		size_t n = sp != NULL ? (size_t)(sp - it->label) : strlen(it->label);
		if ((int)n * f->w > text_w)
			n = (size_t)(text_w / f->w) - 1u;
		if (n > sizeof one - 2)
			n = sizeof one - 2;
		memcpy(one, it->label, n);
		one[n] = 0;
		if (it->label[n] != ' ')
			str_copy(one + n, sizeof one - n, GLYPH_ELLIPSIS);
	}
	int lines = two[0] ? 2 : 1;
	int ty = y + h - (lines > 1 ? 1 : 2) - lines * f->h;
	gfx_clip(x + 1, y + 1, w - 2, h - 2);
	gfx_text(f, x + (w - gfx_text_width(f, one)) / 2, ty, one, fg);
	if (two[0])
		gfx_text(f, x + (w - gfx_text_width(f, two)) / 2, ty + f->h, two, fg);

	draw_icon(it->icon, x + (w - scale * ICON_PX) / 2, y + (ty - y - scale * ICON_PX) / 2 + (lines == 1 && scale > 1 ? 2 : 0), scale,
		  focus || dim ? fg : icon_color(icons[it->icon].hue),
		  !focus && !dim && two_tones());

	// The key in the corner; a dot across from it when there is news or the entry is on
	char key[2] = { it->num, 0 };
	gfx_text(L->tiny, x + 3, y + 2, key, small);
	if (it->flags & (UI_ITEM_WARN | UI_ITEM_TEMP)) {
		int d = scale > 1 ? 7 : 5;
		gfx_round_fill(x + w - d - 3, y + 3, d, d, focus ? fg : (it->flags & UI_ITEM_WARN) ? ui_col.warn : ui_col.rx);
	}
	gfx_clip_off();
}

void ui_draw_grid(const radio_view_t *v, const ui_state_t *s, const ui_list_t *l)
{
	int w = gfx_width();
	gfx_clear(ui_col.bg);
	// The icons' colors first: on a 16-color display the ones drawn last get the nearest there is, and the edges of
	// anti-aliased letters can best afford that
	for (uint16_t i = 0; gfx_bpp() == 4 && i < l->count && i < UI_GRID_TILES; i++) {
		ui_item_t it;
		memset(&it, 0, sizeof it);
		l->item(i, &it);
		gfx_fill(0, 0, 1, 1, icon_color(icons[it.icon].hue));
	}
	gfx_fill(0, 0, 1, 1, ICON_FILL);
	int top = ui_draw_top(v, s, l->prefix, l->name);
	int bottom = s->hints || s->toast ? ui_layout.hint_y : gfx_height();
	const int gap = 2;
	for (uint16_t i = 0; i < l->count && i < UI_GRID_TILES; i++) {
		ui_item_t it;
		memset(&it, 0, sizeof it);
		l->item(i, &it);
		if (it.num < '1' || it.num > '9')
			continue;
		int cx = (it.num - '1') % 3, cy = (it.num - '1') / 3;	// where its key is, gaps and all
		int x0 = (w + gap) * cx / 3, x1 = (w + gap) * (cx + 1) / 3 - gap;
		int room = bottom - top - gap;
		int y0 = top + gap + room * cy / 3, y1 = top + gap + room * (cy + 1) / 3 - gap;
		draw_tile(&it, i == l->focus, x0, y0, x1 - x0, y1 - y0);
	}
	ui_draw_banner(s);
	ui_draw_bottom(s, l->hint);
}
#endif
