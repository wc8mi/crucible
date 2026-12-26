// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mockups of docs/crucible/navigation-0.17.md. Design only: never part of a firmware build or a test.
//
//   navMockup DIR		DIR/<class>/<name>.png at each display's own pixel size, and DIR/sheets/<topic>-<class>.png
//				enlarged, each screen under its name
//
// "before" screens are what the UI host simulator draws today (tests/host/sim, the firmware's own core/ui). The others
// are drawn here: the firmware's fonts, colors, layout and list / grid code with proposed content. They are not
// firmware output. Stations and IDs are invented.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include "sim/ui_sim.h"
#include "ui/ui_app.h"
#include "ui/ui_screens.h"
#include "ui/ui_grid.h"
#include "ui/gfx.h"

extern ui_state_t ui_st;	// ui_app.c

#define DOT	"\x81"		// GLYPH_DOT: changed for now
#define ARROW	"\x82"		// GLYPH_ARROW: where PTT goes
#define L	(&ui_layout)

// name: the folder and the sheets' names. geom: the simulator's display. The keys: Reply, the one that closes the
// shortcut list, and the menu key of the board's hints where it has no # beside the display
static const struct { const char *name, *geom, *reply_key, *list_key, *ctx_key; int scale; } classes[] = {
	{ "240x320i10x5", "240x320i10x5", "SK2", "SK2", "#", 2 },	// DM-32UV, DM-36
	{ "160x128", "160x128", "SK2", "SK2", "#", 3 },			// MD-UV380
	{ "160x128-db25d", "160x128", "Hold 0", "P4", "P2", 3 },	// DB25-D PRO
	{ "160x120i5", "160x120i5", "SK2", "SK2", "#", 3 },		// DM-1701
	{ "128x64", "128x64", "Mic D", "D", "#", 3 },			// MD-9600
};
static int cls;
static const char *dir;

static bool mono(void) { return gfx_bpp() == 1; }
static bool tall(void) { return gfx_height() > 200; }
static bool tiny(void) { return gfx_height() <= 64; }
static bool db25d(void) { return strcmp(classes[cls].ctx_key, "P2") == 0; }

// Home's own colors (ui_screens.c where_color, how_color): where PTT goes, and how
static color_t where_c(void) { return mono() ? ui_col.fg : ui_theme_get() == UI_THEME_LIGHT ? RGB565(0, 112, 112) : RGB565(72, 210, 210); }
static color_t how_c(void) { return mono() ? ui_col.fg : ui_theme_get() == UI_THEME_LIGHT ? RGB565(104, 48, 200) : RGB565(184, 150, 255); }
static color_t temp_c(void) { return mono() ? ui_col.fg : ui_col.warn; }

static void script(const char *s)
{
	char err[200] = "";
	sim_reset(sim_geom_find(classes[cls].geom), SIM_MAP_K);
	if (!sim_run(s, err, sizeof err)) {
		fprintf(stderr, "%s: \"%s\": %s\n", classes[cls].name, s, err);
		exit(1);
	}
}

// ---- pieces ----------------------------------------------------------------------------------------------------

static void clear_row(int y, int h) { gfx_fill(0, y, gfx_width(), h, ui_col.bg); }

// One value: in its color, or inverse when what was received is not what PTT would use
static int value(const font_t *f, int x, int y, const char *t, color_t c, bool differs)
{
	return differs ? gfx_text_bg(f, x, y, t, ui_col.bg, c) : gfx_text(f, x, y, t, c);
}

// The key that has Context's job. The DB25-D PRO has it on two keys, one on the microphone and one on the front
static const char *ctx_keys(void) { return db25d() ? "Hold # / P2" : classes[cls].ctx_key; }

// Text with a number in it is cut at its end. gfx_text_fit cuts the middle, where the number is
static const char *cut_end(const font_t *f, const char *t, int w, char *out, size_t cap)
{
	snprintf(out, cap, "%s", t);
	size_t n = strlen(out);
	while (n > 0 && gfx_text_width(f, out) > w)
		out[--n] = 0;
	return out;
}

// A value changed for now has the dot before it, in the temporary color
static int marked(const font_t *f, int x, int y, const char *t, color_t c, bool temp)
{
	char fit[64];
	if (temp)
		x = gfx_text(f, x, y, DOT, temp_c());
	cut_end(f, t, gfx_width() - x, fit, sizeof fit);
	return gfx_text(f, x, y, fit, temp ? temp_c() : c);
}

static void hint(const char *t)
{
	gfx_fill(0, L->hint_y, gfx_width(), gfx_height() - L->hint_y, ui_col.bg);
	ui_draw_hint(t, false);
}

// fmt's %s is a key's name
static const char *with(const char *fmt, const char *key)
{
	static char b[4][96];
	static int n;
	n = (n + 1) & 3;
	snprintf(b[n], sizeof b[n], fmt, key);
	return b[n];
}
static const char *with_key(const char *fmt) { return with(fmt, classes[cls].reply_key); }

// Home's talk line and chips. ts_from: the timeslot comes with the talkgroup
typedef struct { const char *tg, *ts, *cc, *pw; bool t_tg, t_ts, t_cc, t_pw, ts_from; } home_t;

static void home_rows(const home_t *h)
{
	const font_t *m = L->medium, *s = L->small;
	clear_row(L->talk_y, m->h);
	int x = gfx_text(m, 0, L->talk_y, ARROW, ui_col.dim);
	marked(m, x, L->talk_y, h->tg, where_c(), h->t_tg);
	clear_row(L->chips_y, s->h);
	x = 0;
	if (h->ts_from)
		x = gfx_text(s, x, L->chips_y, ARROW, ui_col.dim);
	x = marked(s, x, L->chips_y, h->ts, how_c(), h->t_ts) + s->w;
	x = marked(s, x, L->chips_y, h->cc, how_c(), h->t_cc) + s->w;
	marked(s, x, L->chips_y, h->pw, how_c(), h->t_pw);
}

// A call, on the screen the simulator drew: only the rows that change are drawn again. The timeslot and the code sit
// beside the caller's ID (128x64: at the right of the name), then the talkgroup, then where PTT goes
typedef struct {
	const char *id;		// "ID 9991234"
	const char *tg, *ts, *cc;	// ts NULL: the mode has none
	bool d_tg, d_ts, d_cc;
	const char *ptt;	// where PTT goes
} call_t;

static int text_y(const char *t)
{
	int x, y, w, h;
	if (!sim_text_bounds(t, &x, &y, &w, &h)) {
		fprintf(stderr, "%s: no \"%s\" on the screen\n", classes[cls].name, t);
		exit(1);
	}
	return y;
}

// y: the ID's row (128x64: the name's)
static void call_rows(const call_t *c, int y)
{
	const font_t *s = L->small;
	int x = 0, w = gfx_width();
	if (tiny()) {
		x = w - s->w * (int)(strlen(c->cc) + (c->ts ? strlen(c->ts) + 1 : 0));
		gfx_fill(x - 1, y, w - x + 1, s->h, ui_col.bg);
	} else {
		clear_row(y, s->h);
		if (c->id != NULL)
			x = gfx_text(s, 0, y, c->id, ui_col.dim) + s->w;
	}
	if (c->ts != NULL)
		x = value(s, x, y, c->ts, how_c(), c->d_ts) + s->w;
	value(s, x, y, c->cc, how_c(), c->d_cc);
	y += s->h;
	clear_row(y, s->h);
	char b[64];
	cut_end(s, c->tg, w, b, sizeof b);
	value(s, 0, y, b, where_c(), c->d_tg);
	y += s->h;
	snprintf(b, sizeof b, "PTT %s", c->ptt);
	if (gfx_text_width(s, b) > w)
		snprintf(b, sizeof b, ARROW "%s", c->ptt);	// the longest values: the arrow in place of the word
	if (tall()) {
		clear_row(226, 2 * s->h);
		y = 244;
		if (c->d_tg || c->d_ts || c->d_cc)
			gfx_text(s, 0, y - s->h, with_key("%s replies to this call"), ui_col.dim);
	}
	clear_row(y, tiny() ? s->h : s->h + 3);
	gfx_text(s, 0, y, b, ui_col.fg);
}

// ---- lists -----------------------------------------------------------------------------------------------------

typedef struct { const char *label, *value; uint8_t icon, flags; } row_t;
static const row_t *rows;
static bool numbered;
static const char *row_keys;	// each row's number, where they have gaps

static void row_item(uint16_t i, ui_item_t *it)
{
	const font_t *f = L->small;
	snprintf(it->value, sizeof it->value, "%s", rows[i].value ? rows[i].value : "");
	int room = gfx_width() - 4 - (it->value[0] ? gfx_text_width(f, it->value) + f->w : 0) - (numbered ? 2 * f->w : 0);
	cut_end(f, rows[i].label, room, it->label, sizeof it->label);
	it->num = !numbered ? 0 : row_keys ? row_keys[i] : i < 9 ? (char)('1' + i) : '0';
	it->icon = rows[i].icon;
	it->flags = rows[i].flags;
}

static void menu(const char *title, const char *name, const row_t *r, int n, int focus, bool grid, bool num, const char *hint_text)
{
	static uint16_t top;
	top = 0;
	rows = r;
	numbered = num;
	ui_list_t l = { .prefix = title, .name = name, .count = (uint16_t)n, .focus = (uint16_t)focus, .top = &top,
			.item = row_item, .hint = hint_text };
	if (grid && ui_grid_fits())
		ui_draw_grid(sim_view(), &ui_st, &l);
	else
		ui_draw_list(sim_view(), &ui_st, &l);
}
#define COUNT(a)	((int)(sizeof(a) / sizeof(a)[0]))

// The Quick Menu's tiles, as draw_quick_tiles lays them out; st 0 plain, 1 on, 2 off, 3 for now, 4 not here
typedef struct { const char *label, *value; uint8_t icon, st; } tile_t;
#define VFO_MEM(v)	{ tiny() ? "VFO/MEM" : "VFO", v, ICON_VFO_MEM, 0 }

#define ICON_VFO_MEM	255	// drawn here: two arrows, there and back

static void vfo_mem_icon(int x, int y, color_t c)
{
	int w = UI_ICON_PX, a = w / 4, u = y + w / 4, d = y + w * 3 / 4 - 1;
	gfx_fill(x + 1, u, w - 2, 2, c);
	gfx_fill(x + 1, d, w - 2, 2, c);
	for (int i = 0; i < a; i++) {
		gfx_fill(x + w - 2 - i, u - i, 1, 2 * i + 2, c);
		gfx_fill(x + 1 + i, d - i, 1, 2 * i + 2, c);
	}
}

static void quick(const tile_t *t, int page, const char *name, int focus)
{
	static row_t r[9];
	const char *title = page == 1 ? "Quick 1/2" : "Quick 2/2";
	if (gfx_width() < 150) {
		for (int i = 0; i < 9; i++) {
			static char v[9][24];
			snprintf(v[i], sizeof v[i], "%s%s", t[i].st == 3 ? DOT : "", t[i].value);
			r[i] = (row_t){ t[i].label, v[i], 0, t[i].st == 3 ? UI_ITEM_TEMP : t[i].st == 4 ? UI_ITEM_DIM : 0 };
		}
		menu(title, name, r, 9, focus, false, true, "P1 page  Back exit");	// the front of the radio has no numbers
		return;
	}
	int w = gfx_width(), h = gfx_height();
	gfx_clear(ui_col.bg);
	int top = ui_draw_top(sim_view(), &ui_st, title, name);
	int bottom = tall() ? L->hint_y : h, gh = bottom - top;
	const font_t *lf = L->small, *vf = L->medium;
	if (gh / 3 < lf->h + vf->h + 2)
		vf = lf;
	for (int i = 0; i < 9; i++) {
		int cx = i % 3, cy = i / 3;
		int x0 = w * cx / 3, x1 = w * (cx + 1) / 3 - (cx == 2), y0 = top + gh * cy / 3, y1 = top + gh * (cy + 1) / 3 - (cy == 2);
		bool ok = t[i].st != 4, f = i == focus;
		color_t fg = ok ? ui_col.fg : ui_col.line;
		if (f) {
			gfx_fill(x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1, ui_col.focus);
			fg = ok ? ui_col.focus_fg : ui_col.dim;
		}
		bool icon = UI_QUICK_ICONS && y1 - y0 >= lf->h + UI_ICON_PX + vf->h + 8;
		if (icon && t[i].icon == ICON_VFO_MEM)
			vfo_mem_icon(x0 + (x1 - x0 + 1 - UI_ICON_PX) / 2, y0 + lf->h + 5, ok && !f ? ui_icon_color(MENU_ICON_Q_TO_VFO) : fg);
		else if (icon)
			ui_icon_draw(t[i].icon, x0 + (x1 - x0 + 1 - UI_ICON_PX) / 2, y0 + lf->h + 5, ok && !f ? ui_icon_color(t[i].icon) : fg, ok && !f);
		gfx_rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, ui_col.line);
		gfx_clip(x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1);
		char key[2] = { (char)('1' + i), 0 }, fit[24];
		int nx = gfx_text(lf, x0 + 2, y0 + 1, key, fg) + lf->w / 2;
		color_t vc = f ? fg : t[i].st == 1 ? ui_color_on() : t[i].st == 2 ? ui_col.dim : t[i].st == 3 ? temp_c() : fg;
		char v[24];
		snprintf(v, sizeof v, "%s%s", t[i].st == 3 ? DOT : "", t[i].value);
		if (t[i].st == 3 && gfx_text_width(lf, v) > x1 - x0 - 2) {	// a long number: its dot goes to the label
			snprintf(v, sizeof v, "%s", t[i].value);
			nx = gfx_text(lf, nx, y0 + 1, DOT, vc);
		}
		gfx_text_fit(lf, t[i].label, x1 - nx - 1, fit, sizeof fit);
		gfx_text(lf, nx, y0 + 1, fit, f ? fg : ok ? ui_col.dim : fg);
		const font_t *tf = gfx_text_width(vf, v) <= x1 - x0 - 2 ? vf : lf;
		int vy = icon ? y1 - tf->h - 2 : y0 + 1 + lf->h + (y1 - y0 - lf->h - tf->h) / 2;
		gfx_text(tf, x0 + (x1 - x0 + 1 - gfx_text_width(tf, v)) / 2, vy, v, vc);
		gfx_clip_off();
	}
	if (tall())
		hint("* page  Back exit");
}

// ---- the screens -----------------------------------------------------------------------------------------------

#define CALL_IN	"rx:9991234,91,g wait:1000"
// Any change for now: the channel name's dot and the hint come with it
#define POWER_UP	"quick 1 up ok wait:3000 long:back wait:500"
#define NXDN	"chkind:3,nxdn,COUNTY_NXDN dlpos:3 dlmode:nxdn wait:200 "

static void b_menu(void) { script("ok"); }
static void a_menu(void)
{
	const row_t r[] = {
		{ "Zones", 0, MENU_ICON_ZONES, 0 }, { "Channels", 0, MENU_ICON_CHANNELS, 0 }, { !tiny() && !tall() ? "Heard" : "Last heard", 0, MENU_ICON_RECENT, 0 },
		{ "Contacts", 0, MENU_ICON_CONTACTS, 0 }, { "Messages", 0, MENU_ICON_MESSAGES, 0 }, { "Tools", 0, MENU_ICON_TOOLS, 0 },
		{ "Settings", 0, MENU_ICON_SETTINGS, 0 }, { tiny() ? "Talkgroups" : "TG list", 0, MENU_ICON_ROOMS, 0 }, { "View", 0, MENU_ICON_IDENTIFY, 0 },
	};
	script("ok");
	menu(NULL, NULL, r, COUNT(r), 0, true, true, "1-9 open  Back");
}

static void b_quick(void) { script("quick"); }
static void quick_dmr(int focus)
{
	const tile_t t[] = {
		{ "Power", "1W", MENU_ICON_Q_POWER, 0 }, { tiny() ? "Timeslot" : "Slot", "TS1", MENU_ICON_Q_TIMESLOT, 0 },
		{ "Color", "CC1", MENU_ICON_Q_COLOR, 0 }, VFO_MEM("VFO A"),
		{ "Reply", "TG 91", MENU_ICON_Q_TALK_TO, 1 }, { "Listen", "Match", MENU_ICON_Q_DMON, 0 },
		{ "Dual", "Off", MENU_ICON_Q_DUAL, 2 }, { tiny() ? "Talkgroup" : "TG", "3100", MENU_ICON_Q_GROUP, 0 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	script("quick");
	quick(t, 1, "COUNTY DMR", focus);
}
static void a_quick(void) { quick_dmr(4); }

static void b_settings(void) { script("ok 7"); }
static void b_talk(void) { script("ok 7 3"); }
static void a_talk(void)
{
	const row_t r[] = {
		{ "Listen to", 0, MENU_ICON_IDENTIFY, 0 }, { "Reply & TX", 0, MENU_ICON_LAST_CALLER, 0 }, { "Scan & dual", 0, MENU_ICON_SCAN, 0 },
		{ tiny() ? "Microphone" : "Mic", 0, MENU_ICON_TALK, 0 }, { "RX audio", 0, MENU_ICON_SOUND, 0 }, { "TX audio", 0, MENU_ICON_RSSI_GRAPH, 0 },
		{ "FM & VFO", 0, MENU_ICON_TONE_SEARCH, 0 }, { "Digital", 0, MENU_ICON_CONNECT, 0 }, { "Repeater", 0, MENU_ICON_SFR, 0 },
	};
	script("ok 7 3");
	menu("Talk & Listen", NULL, r, COUNT(r), 0, true, true, "1-9 open  Back");
}

static void b_monitor(void) { script("quick 6 wait:200"); }
static void a_listen(void)
{
	const row_t r[] = {
		{ "Talkgroup", DOT "All", 0, UI_ITEM_TEMP }, { "Timeslot", "Match TS1", 0, 0 }, { "Color code", "Match CC1", 0, 0 },
		{ "Open all three", 0, 0, 0 },
	};
	script("quick");
	menu("Listen", "COUNTY DMR", r, COUNT(r), 0, false, true, "OK change  Back");
}

static void b_call(void) { script(CALL_IN); }
static void call_dmr(const char *theme, bool tg, bool ts, bool cc)
{
	call_t c = { "ID 9991234", tg ? "TG 91 World" : "TG 3100 USA", ts ? "TS2" : "TS1", cc ? "CC7" : "CC1", tg, ts, cc,
		     "TG 3100 TS1 CC1" };
	char b[100];
	snprintf(b, sizeof b, "%s rx:9991234,%s,g%s wait:1000", theme, tg ? "91" : "3100", tiny() ? ",N0CALL" : "");	// a row for it
	script(b);
	call_rows(&c, tiny() ? text_y("Joe") : text_y("ID 9991234  TS1"));
}
// Stage 1: today's call screen, with the plain PTT line in place of "PTT replies" and no new color. 128x64: the name one
// size smaller and today's timeslot beside it, to make room for the line
static void a_call_stage1(void)
{
	const font_t *s = L->small;
	if (tiny()) {
		call_t c = { "ID 9991234", "TG 91 World", "TS1", "", true, false, false, "TG 3100 TS1 CC1" };
		script("rx:9991234,91,g,N0CALL wait:1000");
		call_rows(&c, text_y("Joe"));
		return;
	}
	script(CALL_IN);
	int y = tall() ? 244 : text_y("ID 9991234  TS1") + 2 * s->h;
	if (tall())
		clear_row(226, 2 * s->h);
	clear_row(y, s->h + 3);
	gfx_text(s, 0, y, "PTT TG 3100 TS1 CC1", ui_col.fg);
}
static void a_call_same(void) { call_dmr("", false, false, false); }
static void a_call_tg(void) { call_dmr("", true, false, false); }
static void a_call_ts(void) { call_dmr("", false, true, false); }
static void a_call_cc(void) { call_dmr("", false, false, true); }
static void a_call_all(void) { call_dmr("", true, true, true); }
static void a_call_light(void) { call_dmr("theme:light", true, true, true); }

static const home_t home_plain = { "TG 3100 USA", "TS1", "CC1", "1W", 0, 0, 0, 0, 0 };

static void a_reply_ready(void)
{
	script(CALL_IN " rxend wait:1500");
	home_rows(&home_plain);
	hint(tiny() ? "D Reply TG 91  OK Menu" : db25d() ? "Hold 0 Reply 91  OK Menu" : with_key("%s Reply TG 91  OK Menu"));
}
static void a_reply_stuck(void)
{
	static const home_t h = { "TG 91 World", "TS2", "CC7", "1W", true, true, true, false, false };
	script(CALL_IN " rxend wait:500 " POWER_UP);
	home_rows(&h);
	hint("Hold OK save  Back undo");
}

static void b_temp(void) { script("long:ctx down ok wait:3000 " POWER_UP); }
static void a_temp(void)
{
	static const home_t h = { "TG 93 N.Amer", "TS2", "CC1", "5W", true, true, false, true, false };
	script(POWER_UP);
	home_rows(&h);
	hint("Hold OK save  Back undo");
}
static void a_temp_fm(void)
{
	const font_t *s = L->small;
	script("down wait:300 " POWER_UP);
	clear_row(L->chips_y, s->h);
	int x = gfx_text(s, 0, L->chips_y, "T100.0", how_c()) + s->w;
	x = marked(s, x, L->chips_y, "SQ5", how_c(), true) + s->w;
	marked(s, x, L->chips_y, "5W", how_c(), true);
	hint("Hold OK save  Back undo");
}
static void a_tg_slot(void)
{
	static const home_t h = { "TG 3125 Mass", "TS2", "CC1", "1W", true, false, false, false, true };
	script(POWER_UP);
	home_rows(&h);
	hint("Hold OK save  Back undo");
}

// 9 is Satellite in every one of these: assigned in after-shortcut-replace, in place of the default Display toggle
static const row_t cuts[] = {
	{ "Scan", 0, 0, 0 }, { "Power", 0, 0, 0 }, { "Talkgroups", 0, 0, 0 }, { "Zones", 0, 0, 0 }, { "Channels", 0, 0, 0 },
	{ "Contacts", 0, 0, 0 }, { "Dual watch", 0, 0, 0 }, { "Monitor", 0, 0, 0 }, { "Satellite", 0, 0, 0 }, { "Listen", 0, 0, 0 },
};
static void a_cut_list(void)
{
	script("ok");
	menu("Shortcuts", NULL, cuts, COUNT(cuts), 0, false, true, with("Press 0-9  %s closes", classes[cls].list_key));
}
static void a_cut_assign(void)
{
	script("ok 6 down down down down down");
	hint("Satellite: press 0-9");
}
static void a_cut_replace(void)
{
	script("ok 6 down down down down down");
	hint("9 replaces Display. OK");
}
static void a_cut_settings(void)
{
	static row_t r[10];
	static const char *const n[] = { "1 Scan", "2 Power", "3 Talkgroups", "4 Zones", "5 Channels", "6 Contacts", "7 Dual watch", "8 Monitor", "9 Satellite", "0 Listen" };
	for (int i = 0; i < 10; i++)
		r[i] = (row_t){ n[i], 0, 0, 0 };
	script("ok 7 4");
	menu("Settings", "Shortcuts", r, 10, 8, false, false, with(db25d() ? "%s clear" : "OK change  %s clear  Back", ctx_keys()));
}

static void b_picker(void) { script("long:ctx"); }
static void a_picker(void)
{
	const row_t r[] = {
		{ "Reply: 91 World", "TS2 CC7", 0, 0 }, { "Channel: 3100 USA", "TS1", 0, 0 }, { "91 World", "TS1", 0, 0 },
		{ "93 N.Amer", "TS1", 0, 0 }, { "3125 Mass", ARROW "TS2", 0, 0 }, { "310 TAC 310", ARROW "TS2", 0, 0 },
		{ "Type a number...", 0, 0, 0 }, { "Select contact...", 0, 0, 0 },
	};
	script("long:ctx");
	menu(tiny() ? "Talkgroups" : "Talkgroups", tiny() ? NULL : "Mass list", r, COUNT(r), 4, false, false, "PTT TG 3125 TS2 CC1");
}
static void a_manual(void)
{
	const font_t *s = L->small, *b = tall() ? L->large : L->medium;
	script("long:ctx");
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(sim_view(), &ui_st, "Talkgroup", NULL) + 2;
	int x = gfx_text(b, 0, y, "TG 3126", where_c());
	gfx_text(b, x, y, "_", ui_col.dim);
	y += b->h + (tiny() ? 0 : 4);
	gfx_text(s, 0, y, "Not in your contacts", ui_col.dim);
	y += s->h;
	gfx_text(s, 0, y, "TS1 CC1, the channel's", how_c());
	hint(tiny() ? "OK  # Private  Back" : with(db25d() ? "OK  %s Private" : "OK use  %s Private  Back", ctx_keys()));
}

static void b_nxdn(void) { script(NXDN "nxdnrx:1234,7 wait:1000"); }
static void a_nxdn(void)
{
	call_t c = { NULL, "TG 7", NULL, "RAN 5", true, false, true, "TG 1 RAN 1" };
	script(NXDN "nxdnrx:1234,7 wait:1000");
	int y = text_y("RAN 1 PTT: TG 1");
	clear_row(y, L->small->h);
	call_rows(&c, y);
}

static void a_nxdn_listen(void)
{
	const row_t r[] = { { "Talkgroup", "Match", 0, 0 }, { "RAN", DOT "Any", 0, UI_ITEM_TEMP }, { "Open both", 0, 0, 0 } };
	script(NXDN "quick");
	menu("Listen", "COUNTY NXDN", r, COUNT(r), 1, false, true, "OK change  Back");
}

// ---- the DB25-D PRO's own keys ---------------------------------------------------------------------------------

static void d_keys(void)
{
	const row_t r[] = {
		{ "P4 press", "Quick Menu", 0, 0 }, { "P4 hold", "Shortcuts", 0, 0 }, { "P5 press", "Not set", 0, 0 },
		{ "P5 hold", "Not set", 0, 0 }, { "P6 press", "OK", 0, 0 }, { "P6 hold", "OK held", 0, 0 },
		{ "P7 press", "Back", 0, 0 }, { "P7 hold", "Scan skip", 0, 0 },
	};
	script("ok 7 4");
	menu("Settings", "Keys", r, COUNT(r), 7, false, false, NULL);
}
static void d_p5(void)
{
	script("wait:300");
	home_rows(&home_plain);
	ui_draw_hint("P5: set in Settings > Keys", true);
}
static void d_scan(void)
{
	call_t c = { "ID 9991234", "TG 91 World", "TS1", "CC1", true, false, false, "TG 3100 TS1 CC1" };
	script(CALL_IN);
	call_rows(&c, text_y("ID 9991234  TS1"));
	hint("Hold P7 skip  P7 stop");
}
// Skipped: the scan moves on, and PTT goes back to the channel it was started on
static void skipped(const char *bottom, bool warn)
{
	const font_t *s = L->small, *m = L->medium;
	script("wait:300");
	int top = ui_draw_top(sim_view(), &ui_st, "Scan", "Local repeaters"), y = top + 4;
	gfx_fill(0, top, gfx_width(), gfx_height() - top, ui_col.bg);
	gfx_text(m, 0, y, "Scanning...", ui_col.fg);
	y += m->h + 4;
	gfx_text(s, 0, y, "Skipped: COUNTY DMR", ui_col.dim);
	y += 2 * s->h;
	gfx_text(s, 0, y, "PTT: LOCAL FM", ui_col.fg);
	if (warn)
		ui_draw_hint(bottom, true);
	else
		hint(bottom);
}
static void d_skipped(void) { skipped("P7 stop", false); }
// The first second after the skip: PTT sends nothing, although its new target is on the screen already
static void d_refused(void) { skipped("Not sent: target changed", true); }
static void d_private(void)
{
	script("rx:9991234,9990001,p wait:1000 rxend wait:1500");
	home_rows(&home_plain);
	gfx_text_bg(L->small, 2, text_y("PTT replies"), "Private call", ui_col.fg, ui_col.hint_bg);	// today's banner says PTT replies
	ui_draw_hint("Q1ABC: OK to reply privately", true);
}

// ---- the longest legal values ----------------------------------------------------------------------------------

#define LONG_ID	"16776415"

static void l_home(void)
{
	static const home_t h = { "TG " LONG_ID " Statewide", "TS2", "CC15", "2.5W", true, true, true, true, false };
	script(CALL_IN " rxend wait:500 " POWER_UP);
	home_rows(&h);
	hint("Hold OK save  Back undo");
}
static void l_ready(void)
{
	script(CALL_IN " rxend wait:1500");
	home_rows(&home_plain);
	hint(tiny() ? "D Reply TG " LONG_ID "  OK Menu" : with_key("%s Reply TG " LONG_ID "  OK Menu"));
}
static void long_call(const char *ts, bool d_ts, const char *ptt)
{
	call_t c = { "ID " LONG_ID, "TG " LONG_ID " Statewide", ts, "CC15", true, d_ts, true, ptt };
	script(tiny() ? "rx:9991234," LONG_ID ",g,N0CALL wait:1000" : "rx:9991234," LONG_ID ",g wait:1000");
	call_rows(&c, tiny() ? text_y("Joe") : text_y("ID 9991234  TS1"));
}
static void l_call(void) { long_call("TS2", true, "TG 16776414 TS1 CC14"); }
static void l_direct(void) { long_call(NULL, false, "TG 16776414 CC14 Direct"); }
static void l_nxdn(void)
{
	call_t c = { NULL, "TG 65519 Statewide", NULL, "RAN 63", true, false, true, "TG 65518 RAN 62" };
	script(NXDN "nxdnrx:1234,65519 wait:1000");
	int y = text_y("RAN 1 PTT: TG 1");
	clear_row(y, L->small->h);
	call_rows(&c, y);
}
static void l_picker(void)
{
	const row_t r[] = {
		{ "Reply: " LONG_ID " Statewide", "TS2 CC15", 0, 0 }, { "Channel: 16776414 Regional", "TS1", 0, 0 },
		{ "16776413 Emergency Services", ARROW "TS2", 0, 0 }, { "16776413 Emergency Services", ARROW "TS1", 0, 0 },
		{ "Type a number...", 0, 0, 0 }, { "Select contact...", 0, 0, 0 },
	};
	script("long:ctx");
	menu("Talkgroups", tiny() ? NULL : "Mass list", r, COUNT(r), 2, false, false, "PTT TG 16776413 TS2 CC15");
}
static void l_quick(void)
{
	const tile_t t[] = {
		{ "Power", "2.5W", MENU_ICON_Q_POWER, 3 }, { tiny() ? "Timeslot" : "Slot", "TS2", MENU_ICON_Q_TIMESLOT, 3 },
		{ "Color", "CC15", MENU_ICON_Q_COLOR, 3 }, VFO_MEM("VFO A"),
		{ "Reply", LONG_ID, MENU_ICON_Q_TALK_TO, 1 }, { "Listen", "Open", MENU_ICON_Q_DMON, 3 },
		{ "Dual", "Off", MENU_ICON_Q_DUAL, 2 }, { tiny() ? "Talkgroup" : "TG", LONG_ID, MENU_ICON_Q_GROUP, 3 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	script("quick");
	quick(t, 1, "COUNTY DMR", 0);
}

// Page 2 of the Quick Menu. fm: the channel's mode; vfo: in a VFO
static void page2(const char *name, bool fm, bool vfo, int focus)
{
	const tile_t t[] = {
		{ "Mode", tiny() && !vfo ? "-" : fm ? "FM" : "DMR", MENU_ICON_Q_MODE, vfo ? 0 : 4 },
		{ tiny() ? "Copy to VFO" : "To VFO", vfo ? "-" : "Copy", MENU_ICON_Q_TO_VFO, vfo ? 4 : 0 },
		{ tiny() ? "TX freq" : "TX", vfo ? "Same" : "-", MENU_ICON_Q_SPLIT, vfo ? 0 : 4 },
		{ tiny() ? "Talkaround" : "Direct", tiny() && vfo ? "-" : "Off", MENU_ICON_Q_TALK_TO, vfo ? 4 : 2 },
		{ tiny() ? "Reverse" : "Rev", tiny() && (vfo || !fm) ? "-" : "Off", MENU_ICON_Q_DUAL, fm && !vfo ? 2 : 4 },
		{ "Scan", vfo ? "Band" : "Zone", MENU_ICON_SCAN, 0 },
		{ tiny() ? "Quick Watch" : "Watch", "Open", MENU_ICON_IDENTIFY, 0 },
		{ tiny() ? "Satellite" : "Sat", "Open", MENU_ICON_SATELLITE, 0 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	quick(t, 2, name, focus);
}
static void a_quick2(void) { script("quick"); page2("COUNTY DMR", false, false, 0); }

static void fm_quick(void)
{
	const tile_t t[] = {
		{ "Power", "1W", MENU_ICON_Q_POWER, 0 }, { tiny() ? "Squelch" : "Sql", "3", MENU_ICON_Q_SQUELCH, 0 },
		{ "Tone", "100.0", MENU_ICON_Q_TONE, 0 }, VFO_MEM("VFO A"),
		{ tiny() ? "Talkaround" : "Direct", "Off", MENU_ICON_Q_TALK_TO, 2 }, { tiny() ? "Monitor" : "Mon", "Off", MENU_ICON_Q_MONITOR, 2 },
		{ "Dual", "Off", MENU_ICON_Q_DUAL, 2 }, { "Width", "25k", MENU_ICON_Q_WIDTH, 0 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	script("down wait:300 quick");
	quick(t, 1, "COUNTY FM", 4);
}
static void fm_quick2(void) { script("down wait:300 quick"); page2("COUNTY FM", true, false, 4); }

static void vfo_quick(void)
{
	const tile_t t[] = {
		{ "Power", "1W", MENU_ICON_Q_POWER, 0 }, { tiny() ? "Timeslot" : "Slot", "TS1", MENU_ICON_Q_TIMESLOT, 0 },
		{ "Color", "CC1", MENU_ICON_Q_COLOR, 0 }, VFO_MEM("MEM"),
		{ "Reply", "TG 91", MENU_ICON_Q_TALK_TO, 1 }, { "Listen", "Match", MENU_ICON_Q_DMON, 0 },
		{ "Dual", "Off", MENU_ICON_Q_DUAL, 2 }, { tiny() ? "Talkgroup" : "TG", "3100", MENU_ICON_Q_GROUP, 0 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	script("vfokey wait:2500 quick 4 wait:2500 back wait:300 quick");
	quick(t, 1, "VFO A", 3);
}
static void vfo_quick2(void) { script("vfokey wait:2500 quick 4 wait:2500 back wait:300 quick"); page2("VFO A", false, true, 0); }

// The end of each page, numbers that cannot be used, and the last entry of Tools
static void e_page1(void) { quick_dmr(8); }
static void e_page2(void) { script("quick"); page2("COUNTY DMR", false, false, 8); }
static void e_mode(void) { script("quick"); page2("COUNTY DMR", false, false, 0); ui_draw_hint("Mode: set in the channel", true); }
static void e_reverse(void)
{
	script("quick");
	page2("COUNTY DMR", false, false, 4);
	ui_draw_hint("Repeater operation unavailable", true);
}
static void e_tools(void)
{
	const row_t r[] = {
		{ "WIRES-X", 0, MENU_ICON_ROOMS, UI_ITEM_DIM }, { "USB network", "Serial", MENU_ICON_USB_NET, 0 },
		{ "Diagnostics", 0, MENU_ICON_DIAG, 0 }, { "Hotspot", "Off", MENU_ICON_HOTSPOT, 0 },
		{ "Single-freq repeater", 0, MENU_ICON_SFR, 0 }, { "View", 0, MENU_ICON_IDENTIFY, 0 },
		{ "VFO/MEM", "VFO A", MENU_ICON_Q_TO_VFO, 0 },
	};
	int x, y, w, h, kx, ky, kw, kh;
	script("ok 6 wait:300 9 wait:300");
	row_keys = "1345689";
	menu("Tools", "More", r, COUNT(r), COUNT(r) - 1, true, true, "1-9 open  Back");
	row_keys = NULL;
	if (!ui_grid_fits() || !sim_text_bounds("VFO/MEM", &x, &y, &w, &h) || !sim_text_bounds("9", &kx, &ky, &kw, &kh))
		return;
	// Its own icon, in place of the one of Copy to VFO, between its number and its name
	int left = kx + kw + 1, top = ky - 2;
	gfx_fill(left, top, gfx_width() - left, y - top, ui_col.focus);
	vfo_mem_icon(x + (w - UI_ICON_PX) / 2, top + (y - top - UI_ICON_PX) / 2, ui_col.focus_fg);
}

#define VFO	"vfokey wait:3000 "

// The VFO's name on a Home the simulator drew. b: VFO B
static void vfo_name(bool b)
{
	const font_t *s = L->small;
	const char *n = b ? "VFO B" : "VFO A";
	int x, y, w, h;
	if (L->zone_y >= 0) {
		const radio_view_t *v = sim_view();
		char t[40];
		snprintf(t, sizeof t, "%s", n);
		if (v->ch.mode == RADIO_MODE_DMR && v->ch.tx_hz != v->ch.rx_hz)	// FM: the talk line has it
			snprintf(t, sizeof t, "%s  TX %u.%03u", n, (unsigned)(v->ch.tx_hz / 1000000u), (unsigned)(v->ch.tx_hz / 1000u % 1000u));
		int rw = 0;
		const char *step = sim_text_bounds("Step 12.5k", &x, &y, &w, &h) ? "Step 12.5k" : "Step 25k";
		if (gfx_text_width(s, t) + s->w + gfx_text_width(s, step) <= gfx_width())
			rw = gfx_text_width(s, step);
		clear_row(L->zone_y, s->h);
		gfx_text(s, 0, L->zone_y, t, ui_col.warn);
		if (rw)
			gfx_text(s, gfx_width() - rw, L->zone_y, step, ui_col.dim);
		return;
	}
	y = text_y("VFO");
	x = sim_text_bounds("MHz", &x, &y, &w, &h) ? x + w : 0;
	y = text_y("VFO");
	if (x + s->w / 2 + gfx_text_width(s, n) > gfx_width())
		n += 4;		// the letter alone
	gfx_fill(gfx_width() - 3 * s->w, y, 3 * s->w, s->h, ui_col.bg);
	gfx_text(s, gfx_width() - gfx_text_width(s, n), y, n, ui_col.dim);
}

// The side's number in place of its letter, in the font the tag has
static void side(const char *from, const char *to, bool sel)
{
	const font_t *const fonts[] = { L->large, L->medium, L->small };
	int x, y, w, h;
	if (!sim_text_bounds(from, &x, &y, &w, &h))
		exit(1);
	const font_t *f = L->small;
	for (int i = 0; i < COUNT(fonts); i++)
		if (fonts[i]->h == h && gfx_text_width(fonts[i], from) == w)
			f = fonts[i];
	gfx_fill(x, y, w, h, sel ? ui_col.fg : ui_col.bg);
	gfx_text(f, x, y, to, sel ? ui_col.bg : ui_col.dim);
}

static void b_vfo(void) { script(VFO); }
static void a_vfo(void) { script(VFO); vfo_name(false); }
static void a_vfo_b(void)
{
	script(VFO "long:selectab wait:3000 4 5 3 6 2 5 ok wait:500 quick 4 wait:300 5 4 5 8 6 2 5 ok back wait:3000");
	vfo_name(true);
}
static void b_vfo_dual(void) { script("dualkey wait:3000 vfokey wait:3000"); }
static void a_vfo_dual(void)
{
	const font_t *s = L->small;
	int x, y, w, h;
	script("dualkey wait:3000 vfokey wait:3000");
	side("A", "1", true);
	side("B", "2", false);
	if (sim_text_bounds("VFO", &x, &y, &w, &h)) {
		const font_t *f = h == s->h ? s : L->tiny;
		gfx_fill(x, y, w, h, ui_col.bg);
		gfx_text(f, x < gfx_width() / 2 ? x : x + w - gfx_text_width(f, "VFO B"), y, "VFO B", ui_col.dim);
	} else if (sim_text_bounds("MHz", &x, &y, &w, &h)) {	// no third row: after the frequency
		gfx_text(s, x + w + s->w, y, "VFO B", ui_col.dim);
	}
}
static void b_vfo_zones(void) { script("ok 4 wait:300"); }
static void a_vfo_zones(void)
{
	const row_t r[] = {
		{ "All channels", "40 channels", 0, 0 }, { "Local repeaters", "Here", 0, 0 }, { "Simplex", "12 channels", 0, 0 },
		{ "Hotspots", "12 channels", 0, 0 }, { "Create New Zone", 0, 0, 0 },
	};
	script("ok 4 wait:300");
	menu("Zones", NULL, r, COUNT(r), 1, false, false, "OK go  # channels");
}
static void a_vfo_pane(void)
{
	const row_t r[] = {
		{ "VFO A", "146.520", 0, 0 }, { "VFO B", "On 1", 0, UI_ITEM_DIM },
		{ "Local repeaters", 0, 0, 0 }, { "Simplex", 0, 0, 0 }, { "Hotspots", 0, 0, 0 },
	};
	script("ok 4 wait:300");
	menu("Zone for", "2", r, COUNT(r), 0, false, false, "OK pick  Back");
}

static const struct { const char *topic, *name, *label; void (*draw)(void); } shots[] = {
	{ "menus", "before-menu", "TODAY: main menu", b_menu },
	{ "menus", "after-menu", "PROPOSED: main menu", a_menu },
	{ "menus", "before-quick", "TODAY: Quick Menu", b_quick },
	{ "menus", "after-quick", "PROPOSED: Quick Menu", a_quick },
	{ "quick", "after-quick-dmr", "PROPOSED: DMR channel, page 1", a_quick },
	{ "quick", "after-quick-dmr-2", "PROPOSED: DMR channel, page 2", a_quick2 },
	{ "quick", "after-quick-fm", "PROPOSED: FM channel, page 1", fm_quick },
	{ "quick", "after-quick-fm-2", "PROPOSED: FM channel, page 2", fm_quick2 },
	{ "quick", "after-quick-vfo", "PROPOSED: VFO, page 1", vfo_quick },
	{ "quick", "after-quick-vfo-2", "PROPOSED: VFO, page 2", vfo_quick2 },
	{ "ends", "after-end-1", "PROPOSED: page 1, its last tile", e_page1 },
	{ "ends", "after-end-2", "PROPOSED: page 2, its last tile", e_page2 },
	{ "ends", "after-dimmed-mode", "PROPOSED: 1 on a channel", e_mode },
	{ "ends", "after-dimmed-reverse", "PROPOSED: 5 on DMR", e_reverse },
	{ "ends", "after-tools-vfo", "PROPOSED: Tools, More", e_tools },
	{ "vfo", "before-vfo", "TODAY: in the VFO", b_vfo },
	{ "vfo", "after-vfo-a", "PROPOSED: VFO A", a_vfo },
	{ "vfo", "after-vfo-b", "PROPOSED: VFO B, other TX", a_vfo_b },
	{ "vfo", "before-dual", "TODAY: dual watch", b_vfo_dual },
	{ "vfo", "after-dual", "PROPOSED: sides 1 and 2", a_vfo_dual },
	{ "vfo", "before-zones", "TODAY: Zones", b_vfo_zones },
	{ "vfo", "after-zones", "PROPOSED: Zones", a_vfo_zones },
	{ "vfo", "after-pane-zone", "PROPOSED: a zone for side 2", a_vfo_pane },
	{ "settings", "before-settings", "TODAY AND PROPOSED: Settings", b_settings },
	{ "settings", "before-talk", "TODAY: Talk & listen", b_talk },
	{ "settings", "after-talk", "PROPOSED: Talk & listen", a_talk },
	{ "listen", "before-monitor", "TODAY: digital monitor on", b_monitor },
	{ "listen", "after-listen", "PROPOSED: Listen", a_listen },
	{ "listen", "after-nxdn-listen", "PROPOSED: NXDN Listen", a_nxdn_listen },
	{ "call", "before-call", "TODAY: TG 91 on TG 3100", b_call },
	{ "call", "after-call-stage1", "STAGE 1: the PTT line", a_call_stage1 },
	{ "call", "after-call-same", "PROPOSED: all match", a_call_same },
	{ "call", "after-call-tg", "PROPOSED: TG differs", a_call_tg },
	{ "call", "after-call-ts", "PROPOSED: TS differs", a_call_ts },
	{ "call", "after-call-cc", "PROPOSED: CC differs", a_call_cc },
	{ "call", "after-call-all", "PROPOSED: all differ", a_call_all },
	{ "call", "after-nxdn-call", "PROPOSED: NXDN", a_nxdn },
	{ "call", "before-nxdn-call", "TODAY: NXDN", b_nxdn },
	{ "reply", "after-reply-ready", "PROPOSED: call over, reply ready", a_reply_ready },
	{ "reply", "after-reply-stuck", "PROPOSED: reply set, sticky", a_reply_stuck },
	{ "temporary", "before-temporary", "TODAY: TG and power changed", b_temp },
	{ "temporary", "after-temporary", "PROPOSED: TG, TS, power", a_temp },
	{ "temporary", "after-temporary-fm", "PROPOSED: FM squelch, power", a_temp_fm },
	{ "temporary", "after-talkgroup-slot", "PROPOSED: TG brings TS2", a_tg_slot },
	{ "shortcuts", "after-shortcuts", "PROPOSED: the list", a_cut_list },
	{ "shortcuts", "after-shortcut-assign", "PROPOSED: key held on a menu entry", a_cut_assign },
	{ "shortcuts", "after-shortcut-replace", "PROPOSED: then 9, already used", a_cut_replace },
	{ "shortcuts", "after-shortcut-settings", "PROPOSED: Settings > Keys", a_cut_settings },
	{ "talkgroups", "before-picker", "TODAY: Talk to", b_picker },
	{ "talkgroups", "after-picker", "PROPOSED: Talkgroup List", a_picker },
	{ "talkgroups", "after-manual", "PROPOSED: Type a number", a_manual },
	{ "db25d", "after-keys", "PROPOSED: Settings > Keys", d_keys },
	{ "db25d", "after-p5", "PROPOSED: P5, nothing assigned", d_p5 },
	{ "db25d", "after-scan-stopped", "PROPOSED: scan stopped on a call", d_scan },
	{ "db25d", "after-scan-skipped", "PROPOSED: then P7 held", d_skipped },
	{ "db25d", "after-skip-refused", "PROPOSED: PTT within 1 s of it", d_refused },
	{ "db25d", "after-private", "PROPOSED: reply to a private call", d_private },
	{ "longest", "longest-home", "LONGEST: changed for now", l_home },
	{ "longest", "longest-ready", "LONGEST: reply ready", l_ready },
	{ "longest", "longest-call", "LONGEST: all differ", l_call },
	{ "longest", "longest-direct", "LONGEST: direct", l_direct },
	{ "longest", "longest-nxdn", "LONGEST: NXDN", l_nxdn },
	{ "longest", "longest-picker", "LONGEST: Talkgroup List", l_picker },
	{ "longest", "longest-quick", "LONGEST: Quick Menu", l_quick },
	{ "light", "after-call-light", "PROPOSED: all differ, Light theme", a_call_light },
};

// The DB25-D PRO has the MD-UV380's display: only the screens where its keys show, and its own
static bool drawn(const char *topic)
{
	static const char *const keys[] = { "listen", "call", "reply", "shortcuts", "talkgroups", "db25d" };
	if (!db25d())
		return strcmp(topic, "db25d") != 0 && !(strcmp(topic, "light") == 0 && tiny());	// no themes on a mono display
	for (int i = 0; i < COUNT(keys); i++)
		if (strcmp(topic, keys[i]) == 0)
			return true;
	return false;
}

int main(int argc, char **argv)
{
	char path[600];
	if (argc != 2) {
		fprintf(stderr, "usage: navMockup DIR\n");
		return 2;
	}
	dir = argv[1];
	snprintf(path, sizeof path, "%s/sheets", dir);
	mkdir(path, 0777);
	for (cls = 0; cls < COUNT(classes); cls++) {
		sim_reset(sim_geom_find(classes[cls].geom), SIM_MAP_K);	// tiny() reads this display
		snprintf(path, sizeof path, "%s/%s", dir, classes[cls].name);
		mkdir(path, 0777);
		for (int i = 0; i < COUNT(shots);) {
			int n = i;
			while (n < COUNT(shots) && strcmp(shots[n].topic, shots[i].topic) == 0)
				n++;
			bool skip = !drawn(shots[i].topic);
			if (!skip)
				sim_sheet_begin(n - i, classes[cls].scale);
			for (int k = i; k < n && !skip; k++) {
				shots[k].draw();
				snprintf(path, sizeof path, "%s/%s/%s.png", dir, classes[cls].name, shots[k].name);
				if (!sim_save_png(path, 1) || !sim_sheet_add(shots[k].label))
					return 1;
			}
			if (!skip) {
				snprintf(path, sizeof path, "%s/sheets/%s-%s.png", dir, shots[i].topic, classes[cls].name);
				if (!sim_sheet_save(path))
					return 1;
			}
			i = n;
		}
	}
	return 0;
}
