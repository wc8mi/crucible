// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mockups of docs/design/navigation-0.17.md. Design only: never part of a firmware build or a test.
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

static const struct { const char *name; const char *reply_key; int scale; } classes[] = {
	{ "240x320i10x5", "SK2", 2 },	// DM-32UV, DM-36
	{ "160x128", "SK2", 3 },	// MD-UV380, DB25-D PRO
	{ "160x120i5", "SK2", 3 },	// DM-1701
	{ "128x64", "Orange", 4 },	// MD-9600
};
static int cls;
static const char *dir;

static bool mono(void) { return gfx_bpp() == 1; }
static bool tall(void) { return gfx_height() > 200; }
static bool tiny(void) { return gfx_height() <= 64; }

// Home's own colors (ui_screens.c where_color, how_color): where PTT goes, and how
static color_t where_c(void) { return mono() ? ui_col.fg : ui_theme_get() == UI_THEME_LIGHT ? RGB565(0, 112, 112) : RGB565(72, 210, 210); }
static color_t how_c(void) { return mono() ? ui_col.fg : ui_theme_get() == UI_THEME_LIGHT ? RGB565(104, 48, 200) : RGB565(184, 150, 255); }
static color_t temp_c(void) { return mono() ? ui_col.fg : ui_col.warn; }

static void script(const char *s)
{
	char err[200] = "";
	sim_reset(sim_geom_find(classes[cls].name), SIM_MAP_K);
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

// A value changed for now has the dot before it, in the temporary color
static int marked(const font_t *f, int x, int y, const char *t, color_t c, bool temp)
{
	if (temp)
		x = gfx_text(f, x, y, DOT, temp_c());
	return gfx_text(f, x, y, t, temp ? temp_c() : c);
}

static void hint(const char *t)
{
	gfx_fill(0, L->hint_y, gfx_width(), gfx_height() - L->hint_y, ui_col.bg);
	ui_draw_hint(t, false);
}

static const char *with_key(const char *fmt)
{
	static char b[4][96];
	static int n;
	n = (n + 1) & 3;
	snprintf(b[n], sizeof b[n], fmt, classes[cls].reply_key);
	return b[n];
}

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
	value(s, 0, y, c->tg, where_c(), c->d_tg);
	y += s->h;
	char b[64];
	snprintf(b, sizeof b, "PTT %s", c->ptt);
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

static void row_item(uint16_t i, ui_item_t *it)
{
	snprintf(it->label, sizeof it->label, "%s", rows[i].label);
	snprintf(it->value, sizeof it->value, "%s", rows[i].value ? rows[i].value : "");
	it->num = !numbered ? 0 : i < 9 ? (char)('1' + i) : '0';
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

static void quick(const tile_t *t, const char *name, int focus)
{
	static row_t r[9];
	if (gfx_width() < 150) {
		for (int i = 0; i < 9; i++)
			r[i] = (row_t){ t[i].label, t[i].value, 0, t[i].st == 3 ? UI_ITEM_TEMP : t[i].st == 4 ? UI_ITEM_DIM : 0 };
		menu("Quick", name, r, 9, focus, false, true, "1-9 change  Hold OK save");
		return;
	}
	int w = gfx_width(), h = gfx_height();
	gfx_clear(ui_col.bg);
	int top = ui_draw_top(sim_view(), &ui_st, "Quick", name);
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
			fg = ui_col.focus_fg;
		}
		bool icon = UI_QUICK_ICONS && y1 - y0 >= lf->h + UI_ICON_PX + vf->h + 8;
		if (icon)
			ui_icon_draw(t[i].icon, x0 + (x1 - x0 + 1 - UI_ICON_PX) / 2, y0 + lf->h + 5, ok && !f ? ui_icon_color(t[i].icon) : fg, ok && !f);
		gfx_rect(x0, y0, x1 - x0 + 1, y1 - y0 + 1, ui_col.line);
		gfx_clip(x0 + 1, y0 + 1, x1 - x0 - 1, y1 - y0 - 1);
		char key[2] = { (char)('1' + i), 0 }, fit[24];
		int nx = gfx_text(lf, x0 + 2, y0 + 1, key, fg) + lf->w / 2;
		gfx_text_fit(lf, t[i].label, x1 - nx - 1, fit, sizeof fit);
		gfx_text(lf, nx, y0 + 1, fit, f ? fg : ok ? ui_col.dim : fg);
		color_t vc = f ? fg : t[i].st == 1 ? ui_color_on() : t[i].st == 2 ? ui_col.dim : t[i].st == 3 ? temp_c() : fg;
		char v[24];
		snprintf(v, sizeof v, "%s%s", t[i].st == 3 ? DOT : "", t[i].value);
		const font_t *tf = gfx_text_width(vf, v) <= x1 - x0 - 2 ? vf : lf;
		int vy = icon ? y1 - tf->h - 2 : y0 + 1 + lf->h + (y1 - y0 - lf->h - tf->h) / 2;
		gfx_text(tf, x0 + (x1 - x0 + 1 - gfx_text_width(tf, v)) / 2, vy, v, vc);
		gfx_clip_off();
	}
	if (tall())
		hint("0 All settings  Hold OK save");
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
static void a_quick(void)
{
	const tile_t t[] = {
		{ "Power", "1W", MENU_ICON_Q_POWER, 0 }, { tiny() ? "Timeslot" : "Slot", "TS1", MENU_ICON_Q_TIMESLOT, 0 },
		{ "Color", "CC1", MENU_ICON_Q_COLOR, 0 }, { tiny() ? "Copy to VFO" : "To VFO", "Copy", MENU_ICON_Q_TO_VFO, 0 },
		{ "Reply", "TG 91", MENU_ICON_Q_TALK_TO, 1 }, { "Listen", "Match", MENU_ICON_Q_DMON, 0 },
		{ "Dual", "Off", MENU_ICON_Q_DUAL, 2 }, { tiny() ? "Talkgroup" : "TG", "3100", MENU_ICON_Q_GROUP, 0 },
		{ "Bright", "100%", MENU_ICON_DISPLAY, 0 },
	};
	script("quick");
	quick(t, "COUNTY DMR", 4);
}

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
		{ "Talkgroup", "All", 0, UI_ITEM_TEMP }, { "Timeslot", "Match TS1", 0, 0 }, { "Color code", "Match CC1", 0, 0 },
		{ "Open all three", 0, 0, 0 },
	};
	script("quick");
	menu("Listen", "COUNTY DMR", r, COUNT(r), 0, false, true, tiny() ? "OK change  Hold: default" : "OK change  Hold default");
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
	hint(with_key("%s Reply TG 91  OK Menu"));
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

static const row_t cuts[] = {
	{ "Scan", 0, 0, 0 }, { "Power", 0, 0, 0 }, { "Talkgroups", 0, 0, 0 }, { "Zones", 0, 0, 0 }, { "Channels", 0, 0, 0 },
	{ "Contacts", 0, 0, 0 }, { "Dual watch", 0, 0, 0 }, { "Monitor", 0, 0, 0 }, { "Display toggle", 0, 0, 0 }, { "Listen", 0, 0, 0 },
};
static void a_cut_list(void)
{
	script("ok");
	menu("Shortcuts", NULL, cuts, COUNT(cuts), 0, false, true, with_key(tiny() ? "Hold %s, press 0-9" : "Hold %s and press 0-9"));
}
static void a_cut_assign(void)
{
	script("ok 6 down down down down down");
	char b[64];
	snprintf(b, sizeof b, "%s+9: Satellite? OK", classes[cls].reply_key);
	ui_draw_hint(b, true);
}
static void a_cut_settings(void)
{
	static row_t r[10];
	static const char *const n[] = { "1 Scan", "2 Power", "3 Talkgroups", "4 Zones", "5 Channels", "6 Contacts", "7 Dual watch", "8 Monitor", "9 Satellite", "0 Not set" };
	for (int i = 0; i < 10; i++)
		r[i] = (row_t){ n[i], 0, 0, i == 9 ? UI_ITEM_DIM : 0 };
	script("ok 7 4");
	menu("Settings", "Shortcuts", r, 10, 8, false, false, "OK change  # clear  Back");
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
	menu(tiny() ? "Talkgroups" : "Talkgroups", tiny() ? NULL : "Mass list", r, COUNT(r), 4, false, false, "OK use  Hold OK save");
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
	hint("OK use  # Private  Back");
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
	const row_t r[] = { { "Talkgroup", "Match", 0, 0 }, { "RAN", "Any", 0, UI_ITEM_TEMP }, { "Open both", 0, 0, 0 } };
	script(NXDN "quick");
	menu("Listen", "COUNTY NXDN", r, COUNT(r), 1, false, true, tiny() ? "OK change  Hold: default" : "OK change  Hold default");
}

static const struct { const char *topic, *name, *label; void (*draw)(void); } shots[] = {
	{ "menus", "before-menu", "TODAY: main menu", b_menu },
	{ "menus", "after-menu", "PROPOSED: main menu", a_menu },
	{ "menus", "before-quick", "TODAY: Quick Menu", b_quick },
	{ "menus", "after-quick", "PROPOSED: Quick Menu", a_quick },
	{ "settings", "before-settings", "TODAY AND PROPOSED: Settings", b_settings },
	{ "settings", "before-talk", "TODAY: Talk & listen", b_talk },
	{ "settings", "after-talk", "PROPOSED: Talk & listen", a_talk },
	{ "listen", "before-monitor", "TODAY: digital monitor on", b_monitor },
	{ "listen", "after-listen", "PROPOSED: Listen", a_listen },
	{ "listen", "after-nxdn-listen", "PROPOSED: NXDN Listen", a_nxdn_listen },
	{ "call", "before-call", "TODAY: TG 91 on TG 3100", b_call },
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
	{ "shortcuts", "after-shortcuts", "PROPOSED: key held, no number yet", a_cut_list },
	{ "shortcuts", "after-shortcut-assign", "PROPOSED: assign from a menu", a_cut_assign },
	{ "shortcuts", "after-shortcut-settings", "PROPOSED: Settings > Keys", a_cut_settings },
	{ "talkgroups", "before-picker", "TODAY: Talk to", b_picker },
	{ "talkgroups", "after-picker", "PROPOSED: Talkgroup List", a_picker },
	{ "talkgroups", "after-manual", "PROPOSED: Type a number", a_manual },
	{ "light", "after-call-light", "PROPOSED: all differ, Light theme", a_call_light },
};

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
		snprintf(path, sizeof path, "%s/%s", dir, classes[cls].name);
		mkdir(path, 0777);
		for (int i = 0; i < COUNT(shots);) {
			int n = i;
			while (n < COUNT(shots) && strcmp(shots[n].topic, shots[i].topic) == 0)
				n++;
			bool skip = strcmp(shots[i].topic, "light") == 0 && cls == 3;	// no themes on a mono display
			if (!skip)
				sim_sheet_begin(n - i, classes[cls].scale > 3 ? 3 : classes[cls].scale);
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
