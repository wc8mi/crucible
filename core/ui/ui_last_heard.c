// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Last heard page, and the rows of the list that Home, the scan display and Quick Watch draw too. The list is the
// radio core's (core/radio/last_heard.h): nothing is stored here but which entry is highlighted
#include "config.h"
#if CONFIG_LAST_HEARD
#include <string.h>
#include "ui_last_heard.h"
#include "ui_app.h"
#include "ui_svc.h"
#include "fmt.h"
#include "i18n.h"
#include "gfx.h"
#include "codeplug/codeplug.h"
#include "radio/radio.h"

#define LH_BAR_W	2	// the scroll bar
#define LH_ALL_CALL	16777215u
#define LH_ALL_16	65535u	// the all call of P25 and NXDN

static uint32_t sel;		// the entry highlighted, 0 none
enum { LH_SENT, LH_ROW, LH_TUNE };	// LH_TUNE + RADIO_LH_*
static uint8_t pending;		// the request the radio core's queue had no room for yet, LH_SENT none
static uint32_t asked;		// ... its entry: sel or LAST_HEARD_GONE, or the one to tune
static uint8_t seq;		// the last request's: view.lh_row is its answer once view.lh_ack is this
uint16_t ui_lh_shown;
static last_heard_t row;	// the entry being drawn or read: not on the UI task's stack

unsigned ui_lh_count(void)
{
	unsigned n = 0;
	while (n < LAST_HEARD_MAX && ui_svc_last_heard(n, &row))
		n++;
	return n;
}

// The place of an entry in the list, its data left in row. -1: not there
static int lh_place(uint32_t serial)
{
	for (unsigned i = 0; i < LAST_HEARD_MAX && ui_svc_last_heard(i, &row); i++) {
		if (serial == 0 || row.serial == serial)
			return (int)i;
	}
	return -1;
}

// The place of the highlighted entry, -1 none
static __attribute__((noinline)) int lh_at(void)
{
	return sel != 0 ? lh_place(sel) : -1;
}

bool ui_lh_entry(uint32_t serial, last_heard_t *out)
{
	if (lh_place(serial) < 0)
		return false;
	*out = row;
	return true;
}

uint32_t ui_lh_selected(void)
{
	return sel;
}

static __attribute__((noinline)) void lh_send(void)
{
	if (pending == LH_SENT)
		return;
	if (pending == LH_ROW ? radio_req_last_heard_row(asked, seq) :
				radio_req_last_heard_tune(asked, (uint8_t)(pending - LH_TUNE), seq))
		pending = LH_SENT;
}

static void lh_ask(uint8_t what, uint32_t serial)
{
	pending = what;
	asked = serial;
	seq++;
	lh_send();
}

static void lh_select(uint32_t serial)
{
	if (pending >= LH_TUNE)
		lh_send();
	if (pending >= LH_TUNE)
		return;		// OK or Reply privately goes first: dropped, the next press would call the channel's group
	sel = serial == LAST_HEARD_GONE ? 0 : serial;
	lh_ask(LH_ROW, serial);
	ui_dirty();
}

void ui_lh_tune(uint32_t serial, uint8_t kind)
{
	lh_ask((uint8_t)(LH_TUNE + kind), serial);
}

bool ui_lh_report(uint16_t taken, bool dirty, bool dark)
{
	static uint16_t taken_sent, shown_sent;
	const radio_view_t *v = ui_view();
	uint16_t shown = dark && sel != 0 ? RADIO_LH_DARK : ui_lh_shown;
	if (pending != LH_SENT || v->lh_ack != seq)
		return false;
	if (taken == taken_sent && shown == shown_sent)
		return true;
	// A frame still to be drawn may change whom the screen shows. Without a target from the list nothing depends on
	// it, and a dark display shows no one whatever is drawn
	if (dirty && shown != RADIO_LH_DARK && (sel != 0 || v->lh_to.owner != RADIO_OVERRIDE_NONE))
		return false;
	if (!radio_req_keys_done(taken, shown))
		return false;
	taken_sent = taken;
	shown_sent = shown;
	return true;
}

// A view with the list is in front, or the actions of an entry that was highlighted on one
static bool lh_shown(const radio_view_t *v)
{
	const ui_frame_t *f = ui_frame();
	if (f == NULL)
		return false;
	if (f->scr == SCR_LAST_HEARD || f->scr == SCR_LAST_HEARD_MENU)
		return true;
#if CONFIG_SCAN
	if (f->scr == SCR_HOME && ui_scan_list_shown(v, &ui_st))
		return true;
#else
	(void)v;
#endif
	return false;
}

// The list is still there under a screen opened while PTT was held or on air, or under Home's transmit screen: Back
// or the end of the transmission shows the highlight again. Opened at any other time, a screen ends the highlight
static bool lh_covered(const radio_view_t *v)
{
	static uint8_t at;		// how deep in the stack the list was last, 0 on Home (a scan's)
	static bool away;
	bool locked = v->locked != RADIO_LOCK_NONE;
	bool shown = lh_shown(v);
	if (shown)
		at = ui_depth();
	bool under = at != 0 ? ui_depth() > at : v->scan == SCAN_ZONE && (locked || ui_depth() != 0);
	away = sel != 0 && !shown && under && (locked || away);
	return away;
}

bool ui_lh_tick(const radio_view_t *v)
{
	static uint8_t tunes;
	if (v->lh_tunes != tunes) {	// OK or Reply privately tuned its channel; refused, the page stays
		tunes = v->lh_tunes;
#if CONFIG_QUICK_WATCH
		ui_quickwatch_left();
#endif
		ui_go_home();
	}
	// PTT follows the radio core's highlight, so it is the one shown: ended by its time, or not moved while transmitting.
	// Nothing is sent back: a request would also end the short time in which a press meant for that row is refused
	bool changed = v->lh_ack == seq && v->lh_row != sel;
	if (changed)
		sel = v->lh_row;
	bool covered = lh_covered(v);
	if (sel != 0 && !covered && !lh_shown(v)) {
		// A call took the scan's screen: the operator may be pressing PTT for the entry that was on it
		bool call = ui_frame() != NULL && ui_frame()->scr == SCR_HOME && v->scan == SCAN_ZONE;
		lh_select(call ? LAST_HEARD_GONE : 0);
	} else {
		lh_send();
	}
	return changed;
}

bool ui_lh_key(const input_event_t *ev)
{
	int dir;
	if (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) {
		if (ev->gesture != GESTURE_PRESS && ev->gesture != GESTURE_REPEAT)
			return true;
		dir = ev->action == ACT_NAV_UP ? -1 : 1;
	} else if (ev->action == ACT_ENC_STEP) {
		if (ev->value == 0)
			return true;
		dir = ev->value < 0 ? -1 : 1;
	} else {
		return false;
	}
	if (ui_locked())	// the highlight stays as it is until PTT is released and the tail is over
		return true;
	unsigned n = ui_lh_count();
	if (n == 0)
		return true;
	int at = lh_at();
	if (at < 0)
		at = 0;		// the first key highlights the newest
	else if (at + dir >= 0 && at + dir < (int)n)
		at += dir;
	if (ui_svc_last_heard((unsigned)at, &row))
		lh_select(row.serial);	// sent again at the ends of the list too: it restarts the highlight's time
	return true;
}

// --- Text ---

void ui_lh_who(const last_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (e->mode == RADIO_MODE_FM) {
		char name[CODEPLUG_NAME_LEN + 1];
		if ((e->flags & LAST_HEARD_VFO) == 0 && codeplug_channel_name(e->number, name) && name[0] != '\0')
			sb_str(&b, name);
		else
			sb_freq(&b, e->rx_hz);
		return;
	}
	bool database;
	const char *name = e->id != 0 ? ui_svc_caller_text(e->mode, e->id, &database) : "";
	if (*name)
		sb_str(&b, name);
	else if (e->call[0] != '\0')
		sb_str(&b, e->call);
	else if (e->id != 0)
		sb_u32(&b, e->id, 1);
	else
		sb_chr(&b, '-');
}

static bool lh_all_call(const last_heard_t *e)
{
	return e->dst == (e->mode == RADIO_MODE_DMR ? LH_ALL_CALL : LH_ALL_16);
}

void ui_lh_group(const last_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (e->flags & LAST_HEARD_PRIVATE)
		sb_str(&b, TR(VALUE_PRIVATE, "Private"));
	else if (e->dst != 0) {
		sb_str(&b, "TG ");
		if (lh_all_call(e))
			sb_str(&b, TR(QUICK_VALUE_ALL, "All"));
		else
			sb_u32(&b, e->dst, 1);
	} else if (e->to[0] != '\0') {
		sb_str(&b, e->to);
	} else {
		sb_str(&b, ui_mode_name(e->mode));
	}
}

static void lh_code(sbuf_t *b, const char *name, uint32_t code)
{
	sb_chr(b, ' ');
	sb_str(b, name);
	sb_u32(b, code, 1);
}

// What tells the channel's signal apart: " TS2 CC1", " NAC 293", " RAN 3", " CAN 5", " DG-ID 12"
static __attribute__((noinline)) void lh_codes(sbuf_t *b, uint8_t mode, uint8_t ts, uint16_t code)
{
	const char *name = "CC";
	switch (mode) {
#if CONFIG_P25
	case RADIO_MODE_P25:
		sb_str(b, " NAC ");
		ui_sb_nac(b, code);
		return;
#endif
	case RADIO_MODE_YSF:
		name = "DG-ID ";
		break;
	case RADIO_MODE_M17:
		name = "CAN ";
		break;
	case RADIO_MODE_NXDN:
		name = "RAN ";
		break;
	default:	// DMR
		if (ts != 0)
			lh_code(b, "TS", ts);
		if (code == LAST_HEARD_NO_CODE)
			return;
		break;
	}
	lh_code(b, name, code);
}

// The second line: the mode, the group and the codes
static void lh_details(const last_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	sb_str(&b, ui_mode_name(e->mode));
	if (e->mode == RADIO_MODE_FM) {
		subtone_t t = { .type = e->ts, .value = e->code };
		if (t.type != TONE_NONE) {
			sb_chr(&b, ' ');
			sb_tone(&b, &t);
			if (t.type == TONE_CTCSS)
				sb_str(&b, " Hz");
		}
		return;
	}
	if (e->mode == RADIO_MODE_M17 && e->to[0] != '\0') {
		sb_str(&b, " > ");
		sb_str(&b, e->to);
	} else if (e->dst != 0 || (e->flags & LAST_HEARD_PRIVATE)) {
		char tg[16];
		ui_lh_group(e, tg, sizeof tg);
		sb_chr(&b, ' ');
		sb_str(&b, tg);
	}
	lh_codes(&b, e->mode, e->ts, e->code);
}

// The channel's place in its zone, as the channel list numbers it
static void lh_number(const last_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (e->flags & LAST_HEARD_VFO)
		sb_str(&b, "VFO");
	else
		sb_u32(&b, (uint32_t)e->pos + 1u, 1);
}

const char *ui_lh_why_text(uint8_t why)
{
	switch (why) {
	case RADIO_PTTR_TUNE:
		return TR(LASTHEARD_PTT_OTHER_CHANNEL, "Press OK to tune");
	case RADIO_PTTR_HERE:
		return TR(LASTHEARD_PTT_BACK_FIRST, "Press Back first");
	case RADIO_PTTR_PRIVATE:
		return TR(LASTHEARD_PTT_PRIVATE, "Use Reply privately");
	case RADIO_PTTR_ALL_CALL:
		return TR(LASTHEARD_PTT_ALL_CALL, "All call: no reply");
	case RADIO_PTTR_NO_TARGET:
		return TR(LASTHEARD_PTT_NO_TARGET, "No target to reply to");
	case RADIO_PTTR_CHANGED:
		return TR(LASTHEARD_PTT_CHANGED, "Channel changed");
	case RADIO_PTTR_TIMEOUT:
		return TR(LASTHEARD_PTT_TIMEOUT, "Row timed out");
	case RADIO_PTTR_KEYS:
		return TR(LASTHEARD_PTT_KEYS, "Press PTT again");
	case RADIO_PTTR_CODE:
		return TR(LASTHEARD_PTT_CODE, "Code differs");
	case RADIO_PTTR_UNKNOWN:
		return TR(LASTHEARD_PTT_UNKNOWN, "Code not heard");
	default:
		return NULL;
	}
}

// --- Rows ---

// Text that ends at right. Returns where the next one, left of it, ends
static __attribute__((noinline)) int lh_text_left_of(int right, int y, const char *text, color_t col)
{
	const font_t *t = ui_layout.tiny;
	right -= gfx_text_width(t, text);
	gfx_text(t, right, y, text, col);
	return right - t->w;
}

// Text from x on, its end cut to fit w
static __attribute__((noinline)) void lh_text_fit(const font_t *f, int x, int y, int w, const char *text, color_t col)
{
	char fit[48];
	gfx_text_fit_end(f, text, w, fit, sizeof fit);
	gfx_text(f, x, y, fit, col);
}

// The entry in row at y, rh high
static void __attribute__((noinline)) lh_draw_row(int y, int rh, int w, bool two)
{
	const font_t *f = ui_layout.small, *t = ui_layout.tiny;
	color_t fg = ui_col.fg, sub = ui_col.dim;
	if (sel != 0 && row.serial == sel) {
		gfx_fill(0, y, w, rh, ui_col.focus);
		fg = sub = gfx_bpp() == 1 ? ui_col.bg : ui_col.focus_fg;
	}
	char text[48];
	sbuf_t b;
	int ty = y + (f->h - t->h) / 2;
	// The age, then the encryption mark, from the right: only the name is ever cut
	sb_init(&b, text, sizeof text);
	sb_age_short(&b, last_heard_age(&row, ui_st.now_ms));
	int right = lh_text_left_of(w - 1, ty, text, sub);
	if (row.flags & LAST_HEARD_ENC)
		right = lh_text_left_of(right, ty, "ENC", gfx_bpp() == 1 || fg != ui_col.fg ? fg : ui_col.warn);
	if (!two) {
		ui_lh_group(&row, text, sizeof text);
		if (row.mode != RADIO_MODE_FM && right - gfx_text_width(t, text) > w / 3)
			right = lh_text_left_of(right, ty, text, sub);
	}
	lh_number(&row, text, sizeof text);
	int x = gfx_text(t, 1, ty, text, sub) + t->w;
	ui_lh_who(&row, text, sizeof text);
	lh_text_fit(f, x, y, right - x, text, fg);
	if (two) {
		lh_details(&row, text, sizeof text);
		const font_t *d = gfx_text_width(f, text) <= w - 2 ? f : t;
		lh_text_fit(d, 1, y + f->h + (f->h - d->h) / 2, w - 2, text, sub);
	}
}

bool ui_lh_draw_rows(int y, int bottom, bool all)
{
	const font_t *f = ui_layout.small;
	bool two = bottom - y >= 4 * f->h;
	int rh = two ? 2 * f->h : f->h;
	int rows = (bottom - y) / rh;
	if (rows <= 0)
		return false;
	int n = (int)ui_lh_count();
	int at = lh_at();
	int first = at >= rows ? at - rows + 1 : 0;	// the highlight stays in view
	int w = gfx_width();
	if (all && n > rows) {
		int h = rows * rh, bh = h * rows / n;
		if (bh < 3)
			bh = 3;
		w -= LH_BAR_W + 1;
		gfx_fill(w + 1, y + (h - bh) * first / (n - rows), LH_BAR_W, bh, ui_col.dim);
	}
	for (int i = first; i < n && i < first + rows; i++, y += rh) {
		if (!ui_svc_last_heard((unsigned)i, &row))
			break;
		// One lookup is under way at a time: the first name missing is asked for, the others on later passes
		if (row.id != 0)
			ui_svc_caller_request(row.mode, row.id);
		lh_draw_row(y, rh, w, two);
	}
	return true;
}

// --- The page ---

// From the radio core's own record of it: the text and the transmission can't differ
const char *ui_lh_target(const radio_override_t *o, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (o->mode == RADIO_MODE_FM) {
		if (lh_at() >= 0)
			ui_lh_who(&row, out, cap);
		return out;
	}
	if (o->to[0] != '\0') {
		sb_str(&b, o->to);
	} else if (o->dst != 0) {
		if (!o->priv)
			sb_str(&b, "TG ");
		sb_u32(&b, o->dst, 1);
	}
	if (o->tx_code != RADIO_OVERRIDE_CHANNEL)
		lh_codes(&b, o->mode, o->ts, o->tx_code);
	return out[0] == ' ' ? out + 1 : out;
}

// The bottom line while an entry is highlighted: whom PTT calls, or why it calls no one
static void lh_draw_target(const char *what, bool refused)
{
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->small;
	int w = gfx_width(), h = gfx_height();
	char text[64];
	sbuf_t b;
	sb_init(&b, text, sizeof text);
	sb_str(&b, "PTT: ");
	sb_str(&b, what);
	const char *line = text;
	if (gfx_text_width(f, line) > w - 2)
		f = L->tiny;
	if (gfx_text_width(f, line) > w - 2)
		line = what;	// what happens on PTT is never cut: its label goes first
	bool mono = gfx_bpp() == 1;
	gfx_fill(0, L->hint_y, w, h - L->hint_y, mono ? ui_col.fg : ui_col.hint_bg);
	gfx_text(f, (w - gfx_text_width(f, line)) / 2, L->hint_y + (h - L->hint_y - f->h) / 2, line,
		 mono ? ui_col.bg : refused ? ui_col.warn : ui_col.fg);
}

__attribute__((noinline)) void ui_lh_draw_list(const radio_view_t *v, int y, const char *hint)
{
	int hint_y = ui_layout.hint_y;
	bool target = lh_at() >= 0;
	// What lies over the list goes first and the rows end above it. A toast is one line up: PTT works meanwhile, so
	// the line that says whom it calls stays
	if (target && ui_st.toast != NULL) {
		uint32_t hints = ui_hint_draws;
		ui_layout.hint_y -= ui_layout.small->h;
		ui_layout.hint_y = ui_draw_hint(ui_st.toast, true);
		ui_hint_draws = hints;	// the hint row still holds the target: the volume bar goes to the top
	}
	int bottom = ui_draw_banner(&ui_st);
	ui_layout.hint_y = hint_y;
	bool fits = ui_lh_draw_rows(y, bottom, true);
	if (!target) {
		ui_draw_bottom(&ui_st, hint);
	} else if (v->lh_row != sel) {
		lh_draw_target(ui_lh_why_text(RADIO_PTTR_KEYS), true);	// until the radio core has the highlight
	} else {
		char to[40];
		bool here = v->lh_why == RADIO_PTTR_HERE;
		lh_draw_target(here ? ui_lh_target(&v->lh_to, to, sizeof to) : ui_lh_why_text(v->lh_why), !here);
		if (fits)
			ui_lh_shown = v->lh_target_rev;
	}
}

static void lh_draw(void)
{
	const radio_view_t *v = ui_view();
	char place[8] = "", zone[CODEPLUG_NAME_LEN + 1];
	const char *title = TR(SCAN_LABEL_LAST_HEARD, "Last heard");
	int n = (int)ui_lh_count();
	int at = lh_at();
	if (at >= 0) {
		// The highlighted entry's place in the list, and its zone in the title's place: both fit no display
		sbuf_t b;
		sb_init(&b, place, sizeof place);
		sb_u32(&b, (uint32_t)at + 1u, 1);
		sb_chr(&b, '/');
		sb_u32(&b, (uint32_t)n, 1);
		if ((row.flags & LAST_HEARD_VFO) == 0 && codeplug_zone_name(row.zone, zone))
			title = zone;
	}
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, title, place[0] != '\0' ? place : NULL);
	if (n == 0)
		gfx_text(ui_layout.small, 1, y + 2, TR(EMPTY_NO_CALLS_HEARD, "No calls heard yet"), ui_col.dim);
	ui_lh_draw_list(v, y, TR(LASTHEARD_HINT_PICK, "Up/Down pick  Back"));
}

// --- The actions of an entry ---

enum { LH_REPLY, LH_PIN };
static uint8_t action[2], actions;	// the lines of the menu
static last_heard_t acted;	// the entry its menu was opened on: the highlight may end meanwhile

// Its caller can be called back. The radio core has the last word (radio_req_last_heard_tune)
static bool lh_can_reply(const last_heard_t *e)
{
	switch (e->mode) {
	case RADIO_MODE_M17:
		return e->call[0] != '\0';
	case RADIO_MODE_DMR:
	case RADIO_MODE_P25:
	case RADIO_MODE_NXDN:
		return e->id != 0;
	default:
		return false;		// FM and YSF have no private call
	}
}

// Opens the menu of the entry in row, if anything can be done with it
static __attribute__((noinline)) void lh_menu_open(void)
{
	acted = row;
	actions = 0;
	if (lh_can_reply(&row))
		action[actions++] = LH_REPLY;
#if CONFIG_QUICK_WATCH
	if ((row.flags & LAST_HEARD_VFO) == 0 && ui_quickwatch_free() >= 0)
		action[actions++] = LH_PIN;
#endif
	if (actions != 0)
		ui_push(SCR_LAST_HEARD_MENU, 0);
}

static uint16_t lh_menu_count(void)
{
	return actions;
}

static void lh_menu_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	switch (action[i]) {
	case LH_REPLY:
		sb_str(&b, TR(LASTHEARD_ROW_REPLY_PRIVATE, "Reply privately"));
		break;
#if CONFIG_QUICK_WATCH
	case LH_PIN:
		sb_str(&b, TR(QUICKWATCH_ROW_PIN_SLOT, "Pin to slot "));
		sb_u32(&b, (uint32_t)ui_quickwatch_free() + 1u, 1);
		break;
#endif
	default:
		break;
	}
}

static void lh_menu_select(uint16_t i, bool hold)
{
	(void)hold;
	switch (action[i]) {
	case LH_REPLY:
		ui_lh_tune(acted.serial, RADIO_LH_REPLY);	// ui_lh_tick goes Home once it is tuned
		break;
#if CONFIG_QUICK_WATCH
	case LH_PIN:
		ui_quickwatch_pin(&acted);
		break;
#endif
	default:
		break;
	}
}

const ui_scr_def_t ui_last_heard_menu_screen = {
	.name = "last-heard-menu", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(SCAN_LABEL_LAST_HEARD, "Last heard"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = lh_menu_count, .item = lh_menu_item, .select = lh_menu_select,
};

// --- The page's keys ---

static bool lh_key(const input_event_t *ev)
{
	if (ui_lh_key(ev))
		return true;
	bool menu = ev->action == ACT_CONTEXT ? ev->gesture == GESTURE_PRESS :
		ev->action == ACT_SELECT && ev->gesture == GESTURE_LONG && !ui_has_action(ACT_CONTEXT);
	if (menu) {
		if (lh_at() >= 0 && !ui_locked())
			lh_menu_open();
		return true;
	}
	if (ev->action == ACT_SELECT && ev->gesture == GESTURE_PRESS && lh_at() >= 0 && !ui_locked())
		ui_lh_tune(sel, RADIO_LH_GO);	// never keys the radio. Tuned: ui_lh_tick goes Home
	return ev->action == ACT_SELECT || (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9);
}

static void lh_enter(void)
{
	// Opening the list highlights nothing, so PTT stays as it was
	if (sel != 0 && ui_view()->locked == RADIO_LOCK_NONE)
		lh_select(0);
}

const ui_scr_def_t ui_last_heard_screen = {
	.name = "last-heard", .flags = SF_FIELD,
	.draw = lh_draw, .key = lh_key, .enter = lh_enter,
};
#endif
