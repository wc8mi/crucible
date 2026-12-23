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
#define LH_GONE		0xFFFFFFFFu	// no entry's serial: the radio core ends the highlight as it does itself

static uint32_t sel;		// the entry highlighted, 0 none
static uint32_t sent;		// what the radio core is told: sel, or LH_GONE
static bool pending;		// ... not sent to the radio core yet
static uint8_t end_seen;	// view.lh_end as last handled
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

bool ui_lh_pending(void)
{
	return pending;
}

static void lh_select(uint32_t serial)
{
	sel = serial == LH_GONE ? 0 : serial;
	sent = serial;
	pending = !radio_req_last_heard_row(serial);
	ui_dirty();
}

// A view with the list is in front, or the actions of an entry that was highlighted on one
static bool lh_shown(const radio_view_t *v)
{
	const ui_frame_t *f = ui_frame();
	if (f == NULL)
		return false;
	if (f->scr == SCR_LAST_HEARD)
		return true;
#if CONFIG_QUICK_WATCH
	if (f->scr == SCR_QUICKWATCH_LH)
		return true;
#endif
#if CONFIG_SCAN
	if (f->scr == SCR_HOME && ui_scan_list_shown(v, &ui_st))
		return true;
#else
	(void)v;
#endif
	return false;
}

bool ui_lh_tick(const radio_view_t *v)
{
	bool changed = false;
	if (v->lh_end != end_seen) {
		// The radio core ended a highlight. It is answered with nothing: a request would also end the short time in
		// which a press meant for that row is still refused
		end_seen = v->lh_end;
		if (sel != 0 && !pending && v->lh_row != sel) {
			sel = 0;
			changed = true;
		}
	}
	if (sel != 0 && !lh_shown(v)) {
		// A call took the scan's screen: the operator may be pressing PTT for the entry that was on it
		bool call = ui_frame() != NULL && ui_frame()->scr == SCR_HOME && v->scan == SCAN_ZONE;
		lh_select(call ? LH_GONE : 0);
	} else if (pending)
		pending = !radio_req_last_heard_row(sent);
	return changed;
}

bool ui_lh_key(const input_event_t *ev)
{
	const radio_view_t *v = ui_view();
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
	if (v->state == RS_TX || v->tx_released || v->roger)
		return true;	// the highlight stays as it is while transmitting
	unsigned n = ui_lh_count();
	if (n == 0)
		return true;
	int at = sel != 0 ? lh_place(sel) : -1;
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

// The second line: the mode, the group and what tells the channel's signal apart
static void lh_details(const last_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	sb_str(&b, ui_mode_name(e->mode));
	switch (e->mode) {
	case RADIO_MODE_FM: {
		subtone_t t = { .type = e->ts, .value = e->code };
		if (t.type != TONE_NONE) {
			sb_chr(&b, ' ');
			sb_tone(&b, &t);
			if (t.type == TONE_CTCSS)
				sb_str(&b, " Hz");
		}
		return;
	}
	case RADIO_MODE_YSF:
		lh_code(&b, "DG-ID ", e->code);
		return;
	case RADIO_MODE_M17:
		if (e->to[0] != '\0') {
			sb_str(&b, " > ");
			sb_str(&b, e->to);
		}
		lh_code(&b, "CAN ", e->code);
		return;
	default:
		break;
	}
	if (e->dst != 0 || (e->flags & LAST_HEARD_PRIVATE)) {
		char tg[16];
		ui_lh_group(e, tg, sizeof tg);
		sb_chr(&b, ' ');
		sb_str(&b, tg);
	}
#if CONFIG_DMR
	if (e->mode == RADIO_MODE_DMR) {
		if (e->ts != 0)
			lh_code(&b, "TS", e->ts);
		lh_code(&b, "CC", e->code);
	}
#endif
#if CONFIG_P25
	if (e->mode == RADIO_MODE_P25) {
		sb_str(&b, " NAC ");
		ui_sb_nac(&b, e->code);
	}
#endif
#if CONFIG_NXDN
	if (e->mode == RADIO_MODE_NXDN)
		lh_code(&b, "RAN ", e->code);
#endif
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
		return TR(LASTHEARD_PTT_OTHER_CHANNEL, "Other channel");
	case RADIO_PTTR_HERE:
		return TR(LASTHEARD_PTT_BACK_FIRST, "Press Back first");
	case RADIO_PTTR_PRIVATE:
		return TR(LASTHEARD_PTT_PRIVATE, "Private call");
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
	default:
		return NULL;
	}
}

// --- Rows ---

// The entry in row at y, rh high
static void __attribute__((noinline)) lh_draw_row(int y, int rh, int w, bool two)
{
	const font_t *f = ui_layout.small, *t = ui_layout.tiny;
	color_t fg = ui_col.fg, sub = ui_col.dim;
	if (sel != 0 && row.serial == sel) {
		gfx_fill(0, y, w, rh, ui_col.focus);
		fg = sub = gfx_bpp() == 1 ? ui_col.bg : ui_col.focus_fg;
	}
	char text[48], fit[48];
	sbuf_t b;
	int ty = y + (f->h - t->h) / 2;
	int right = w - 1;
	// The age, then the encryption mark, from the right: only the name is ever cut
	sb_init(&b, text, sizeof text);
	sb_age_short(&b, last_heard_age(&row, ui_st.now_ms));
	right -= gfx_text_width(t, text);
	gfx_text(t, right, ty, text, sub);
	right -= t->w;
	if (row.flags & LAST_HEARD_ENC) {
		right -= gfx_text_width(t, "ENC");
		gfx_text(t, right, ty, "ENC", gfx_bpp() == 1 || fg != ui_col.fg ? fg : ui_col.warn);
		right -= t->w;
	}
	if (!two) {
		ui_lh_group(&row, text, sizeof text);
		int gw = gfx_text_width(t, text);
		if (row.mode != RADIO_MODE_FM && right - gw > w / 3) {
			right -= gw;
			gfx_text(t, right, ty, text, sub);
			right -= t->w;
		}
	}
	lh_number(&row, text, sizeof text);
	int x = gfx_text(t, 1, ty, text, sub) + t->w;
	ui_lh_who(&row, text, sizeof text);
	gfx_text_fit_end(f, text, right - x, fit, sizeof fit);
	gfx_text(f, x, y, fit, fg);
	if (two) {
		lh_details(&row, text, sizeof text);
		const font_t *d = gfx_text_width(f, text) <= w - 2 ? f : t;
		gfx_text_fit_end(d, text, w - 2, fit, sizeof fit);
		gfx_text(d, 1, y + f->h + (f->h - d->h) / 2, fit, sub);
	}
}

void ui_lh_draw_rows(int y, int bottom, bool all)
{
	const font_t *f = ui_layout.small;
	bool two = bottom - y >= 4 * f->h;
	int rh = two ? 2 * f->h : f->h;
	int rows = (bottom - y) / rh;
	if (rows <= 0)
		return;
	int n = (int)ui_lh_count();
	int at = sel != 0 ? lh_place(sel) : -1;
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
}

// --- The page ---

static void lh_draw_target(const char *why)
{
	const ui_layout_t *L = &ui_layout;
	const font_t *f = L->small;
	int w = gfx_width(), h = gfx_height();
	char text[64];
	sbuf_t b;
	sb_init(&b, text, sizeof text);
	sb_str(&b, "PTT: ");
	sb_str(&b, why);
	const char *line = text;
	if (gfx_text_width(f, line) > w - 2)
		f = L->tiny;
	if (gfx_text_width(f, line) > w - 2)
		line = why;	// what happens on PTT is never cut: its label goes first
	bool mono = gfx_bpp() == 1;
	gfx_fill(0, L->hint_y, w, h - L->hint_y, mono ? ui_col.fg : ui_col.hint_bg);
	gfx_text(f, (w - gfx_text_width(f, line)) / 2, L->hint_y + (h - L->hint_y - f->h) / 2, line,
		 mono ? ui_col.bg : ui_col.warn);
}

static void lh_draw(void)
{
	const radio_view_t *v = ui_view();
	char place[8] = "", zone[CODEPLUG_NAME_LEN + 1];
	const char *title = TR(SCAN_LABEL_LAST_HEARD, "Last heard");
	int n = (int)ui_lh_count();
	int at = sel != 0 ? lh_place(sel) : -1;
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
	int bottom = ui_layout.hint_y;
	if (n == 0)
		gfx_text(ui_layout.small, 1, y + 2, TR(EMPTY_NO_CALLS_HEARD, "No calls heard yet"), ui_col.dim);
	else
		ui_lh_draw_rows(y, bottom, true);
	ui_draw_banner(&ui_st);
	// The radio core's word on this entry; until it has the highlight, that there is one
	const char *why = at < 0 ? NULL : ui_lh_why_text(v->lh_row == sel ? v->lh_why : RADIO_PTTR_KEYS);
	if (why != NULL && ui_st.toast == NULL)
		lh_draw_target(why);
	else
		ui_draw_bottom(&ui_st, TR(LASTHEARD_HINT_PICK, "Up/Down pick  Back"));
}

static bool lh_key(const input_event_t *ev)
{
	if (ui_lh_key(ev))
		return true;
	bool actions = ev->action == ACT_CONTEXT ? ev->gesture == GESTURE_PRESS :
		ev->action == ACT_SELECT && ev->gesture == GESTURE_LONG && !ui_has_action(ACT_CONTEXT);
	if (actions) {
#if CONFIG_QUICK_WATCH
		const radio_view_t *v = ui_view();
		if (sel != 0 && v->state != RS_TX && !v->tx_released && !v->roger && lh_place(sel) >= 0 &&
		    (row.flags & LAST_HEARD_VFO) == 0)
			ui_push(SCR_QUICKWATCH_LH, 0);
#endif
		return true;
	}
	// OK never keys the radio or changes the channel here
	return ev->action == ACT_SELECT || (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9);
}

static void lh_enter(void)
{
	// Opening the list highlights nothing, so PTT stays as it was
	if (sel != 0)
		lh_select(0);
}

const ui_scr_def_t ui_last_heard_screen = {
	.name = "last-heard", .flags = SF_FIELD,
	.draw = lh_draw, .key = lh_key, .enter = lh_enter,
};
#endif
