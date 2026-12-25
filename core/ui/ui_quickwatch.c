// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch views (ADR 015): five fixed favorite slots, Channel ↔ Quick Watch resting views,
// Pin to Quick Watch key, style A bars with interference dimming, Last heard on tall panels
// and as a second page on 128x64.
#include "config.h"
#if CONFIG_QUICK_WATCH
#include <string.h>
#include "ui_nav.h"
#include "ui_app.h"
#include "ui_svc.h"
#include "ui_screens.h"
#include "ui_last_heard.h"
#include "fmt.h"
#include "i18n.h"
#include "gfx.h"
#include "hal_time.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "radio/radio.h"
#include "radio/scan.h"
#include "radio/quickwatch.h"

// The 160x128 class, including one row less where the bezel hides a panel row (CONFIG_DISPLAY_INSET_TOP)
#define QW_SMALL_MIN_H	127
// Last heard: tall panels list under the slots, the 160x128 class one Heard line, 64-row panels a second page
#define QW_LH_HAS_LIST	(GFX_MAX_ROWS >= 200 || GFX_MAX_ROWS <= 64)
#define QW_LH_HAS_LINE	(GFX_MAX_ROWS >= QW_SMALL_MIN_H || QW_LH_HAS_LIST)
// The list's rows take the focus here. With CONFIG_LAST_HEARD Down past the slots opens its own page instead
// (ui_last_heard.c), on every panel
#define QW_LH_FOCUS	(QW_LH_HAS_LIST && !CONFIG_LAST_HEARD)

static quickwatch_t qw;
static bool qw_session;		// Quick Watch is the current resting view (scan session)
static bool qw_resume;		// power on: restore Quick Watch if SETTINGS_QW_ON and a slot is filled
static uint8_t qw_sat_return;	// 0 none, 1 Channel, 2 Quick Watch (leave Satellite)
static bool qw_add_focus;	// marker is on the Add channel row
#if QW_LH_FOCUS
static bool qw_lh_focus;	// Last heard page: Down past the last row
static bool qw_lh_from_add;	// Last heard was entered from Add, so Up returns there
#endif
static bool qw_ptt_gated;	// last PTT inhibit sent to the radio task
static bool qw_marker_frozen;
static bool qw_was_holding;

void ui_quickwatch_remember_sat(void);
void ui_quickwatch_leave_sat(void);

static void qw_refresh(void)
{
	if (!radio_get_quickwatch(&qw))
		quickwatch_clear(&qw);
}

static void qw_set_resting(bool on)
{
	(void)ui_svc_setting_set(UI_SET_QW_RESTING, on ? 1 : 0);
}

static void qw_persist_local(void)
{
	uint8_t rec[QUICKWATCH_REC_LEN];
	uint16_t n = quickwatch_pack(&qw, rec, sizeof rec);
	if (n == 0)
		return;
	if (qw.count == 0)
		(void)codeplug_kv_remove(CODEPLUG_KEY_QUICKWATCH);
	else
		(void)codeplug_kv_set(CODEPLUG_KEY_QUICKWATCH, rec, n);
}

// A channel, or the VFO shown, in the next free slot: the radio's, ours and the stored one
__attribute__((noinline)) static int qw_pin_channel(uint16_t zone, uint16_t pos, uint16_t number)
{
	radio_req_quickwatch_pin_channel(zone, pos, number);
	int slot = quickwatch_pin_channel(&qw, zone, pos, number);
	qw_persist_local();
	return slot;
}

static void qw_pin_vfo(const radio_view_t *v)
{
	radio_req_quickwatch_pin_vfo(v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
	(void)quickwatch_pin_vfo(&qw, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
	qw_persist_local();
}

void ui_quickwatch_boot(void)
{
	qw_session = false;
	qw_resume = true;	// try once after the radio is on a channel (Channel fallback if empty)
	qw_sat_return = 0;
	qw_add_focus = false;
#if QW_LH_FOCUS
	qw_lh_focus = false;
	qw_lh_from_add = false;
#endif
	qw_ptt_gated = false;
	qw_marker_frozen = false;
	qw_was_holding = false;
	radio_req_quickwatch_load();	// radio task unpacks sparse CODEPLUG_KEY_QUICKWATCH
}

bool ui_quickwatch_active(void)
{
	const radio_view_t *v = ui_view();
	return qw_session || (v != NULL && v->scan == SCAN_QUICK);
}

bool ui_quickwatch_session(void)
{
	return qw_session;
}

bool ui_quickwatch_on_live(void)
{
	ui_frame_t *f = ui_frame();
	return f != NULL && f->scr == SCR_QUICKWATCH_LIVE;
}

static void qw_stop_session(void)
{
	qw_session = false;
	qw_set_resting(false);	// Channel is the fallback resting view
	if (ui_view()->scan == SCAN_QUICK) {
		radio_req_scan(RSCAN_CANCEL);
		ui_st.scanning = false;
	}
}

// Enter Quick Watch view (starts scan when a slot is filled; empty shows Add channel only)
static bool qw_start_scan(void)
{
	qw_refresh();
#if CONFIG_DUAL_WATCH
	if (ui_st.dual.on)
		ui_dual_stop();
#endif
	qw_session = true;
	qw_set_resting(true);
	if (qw.count != 0) {
		radio_req_scan(RSCAN_QUICK);
		ui_st.scanning = true;
	}
	if (!ui_quickwatch_on_live())
		ui_push(SCR_QUICKWATCH_LIVE, 0);
	return true;
}

// Home, scanning the slots pinned
static void qw_go(void)
{
	ui_go_home();
	(void)qw_start_scan();
	if (qw.count != 0)
		ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
}

// No slot free for another pin: says so
__attribute__((noinline)) static bool qw_full(void)
{
	if (qw.count < QUICKWATCH_MAX)
		return false;
	ui_toast(TR(QUICKWATCH_TOAST_FULL, "Slots full"));
	return true;
}

void ui_quickwatch_key(void)
{
	if (ui_locked())
		return;
	qw_refresh();
	// From Satellite: always go to Quick Watch (ADR 015 D1), never toggle off underneath
	bool from_sat = false;
#if CONFIG_SATELLITE_TLE
	{
		ui_frame_t *f = ui_frame();
		uint8_t scr = f != NULL ? f->scr : SCR_HOME;
		from_sat = (scr == SCR_SATELLITE || scr == SCR_SATELLITE_PASSES);
	}
#endif
	if (from_sat) {
		qw_sat_return = 0;	// this key goes to Quick Watch; do not restore the earlier view
		qw_go();
		return;
	}
	if (ui_quickwatch_active()) {
		qw_stop_session();
		ui_go_home();
		return;
	}
	qw_go();
}

static void qw_toast_already(int slot)
{
	static char msg[32];	// the toast keeps the pointer
	sbuf_t b;
	sb_init(&b, msg, sizeof msg);
	sb_str(&b, TR(QUICKWATCH_TOAST_ALREADY_PREFIX, "Already in slot "));
	sb_u32(&b, (uint32_t)slot + 1u, 1);
	ui_toast(msg);
}

// Pin to Quick Watch key: pin the Channel-view channel. Unpin is the slot menu (Clear slot)
void ui_quickwatch_pin_key(void)
{
	const radio_view_t *v = ui_view();
	if (ui_locked())
		return;
	qw_refresh();
	if (ui_quickwatch_active()) {
		ui_toast(TR(QUICKWATCH_TOAST_PIN_CHANNEL, "Pin from Channel view"));
		return;
	}
	if (v->vfo) {
		int at = quickwatch_find_vfo(&qw, v->ch.rx_hz);
		if (at >= 0) {
			qw_toast_already(at);
			return;
		}
		if (v->ch.rx_hz == 0) {
			ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
			return;
		}
		if (qw_full())
			return;
		qw_pin_vfo(v);
		ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
		return;
	}
	if (v->channel_number == 0) {
		ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
		return;
	}
	int at = quickwatch_find_channel(&qw, v->channel_number);
	if (at >= 0) {
		qw_toast_already(at);
		return;
	}
	if (qw_full())
		return;
	if (qw_pin_channel(v->zone_index, v->zone_pos, v->channel_number) >= 0)
		ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
}

void ui_quickwatch_view_key(void)
{
	ui_frame_t *f = ui_frame();
	if (f != NULL && f->scr == SCR_VIEW) {
		// Second press steps down the list (ADR 015 D1)
		uint16_t n = 2;
#if CONFIG_SATELLITE_TLE
		n = 3;
#endif
		if (n != 0)
			f->focus = (uint16_t)((f->focus + 1u) % n);
		return;
	}
	ui_push(SCR_VIEW, 0);
}

bool ui_quickwatch_toggle_channel(uint16_t zone, uint16_t pos, uint16_t number)
{
	qw_refresh();
	if (quickwatch_find_channel(&qw, number) >= 0) {
		radio_req_quickwatch_unpin_channel(number);
		(void)quickwatch_unpin_channel(&qw, number);
		qw_persist_local();
		return false;
	}
	if (qw.count >= QUICKWATCH_MAX)
		return false;
	(void)qw_pin_channel(zone, pos, number);
	return true;
}

bool ui_quickwatch_channel_pinned(uint16_t number)
{
	qw_refresh();
	return quickwatch_find_channel(&qw, number) >= 0;
}

bool ui_quickwatch_full(void)
{
	qw_refresh();
	return qw.count >= QUICKWATCH_MAX;
}

// --- Stage 2 bars + Stage 3 last-heard (shared scan_heard store); color: blended rx; mono: dither ---

enum { QW_LH_NONE, QW_LH_LINE, QW_LH_LIST, QW_LH_PAGE };

typedef struct {
	int y0;
	int hint_h;
	int free_h;
	int row_h;
	int bars_h;
	int ptt_h;
	int rows;
	int lh;		// QW_LH_*
	bool two_line;	// 160x128+: two lines per slot when ≤3 filled
} qw_layout_t;

static qw_layout_t qw_lay;
static bool qw_lay_ok;
static uint8_t qw_menu_slot;	// slot the slot-menu acts on
static uint16_t qw_pick_zone;	// zone for Add/Set channel picker
static bool qw_pick_set;	// true: Set channel into qw_menu_slot; false: Add to lowest free
enum {
	QW_MENU_HOLD, QW_MENU_SET, QW_MENU_ADD, QW_MENU_UP, QW_MENU_DOWN, QW_MENU_CLEAR, QW_MENU_N
};
enum { QW_LH_TALK, QW_LH_PIN, QW_LH_N };

static int qw_content_y0(void)
{
	return ui_layout.strip_h +
	       (gfx_height() >= UI_TALL_PX ? ui_layout.small->h + 2 : 0);
}

// The channel of a slot. While PTT is held or the radio transmits, the channel loaded is the one on the air: its row
// shows that, not a codeplug change that applies when the transmission ends
static __attribute__((noinline)) bool qw_slot_channel(const quickwatch_pin_t *p, channel_t *ch)
{
	const radio_view_t *v = ui_view();
	if (v->locked != RADIO_LOCK_NONE && !v->vfo && p->number == v->channel_number) {
		*ch = v->ch;
		return true;
	}
	return p->number != 0 && codeplug_channel(p->number, ch);
}

static uint8_t qw_marker_slot(void);

void ui_quickwatch_shown(radio_shown_t *s)
{
	const radio_view_t *v = ui_view();
	qw_refresh();
	const quickwatch_pin_t *p = &qw.pin[qw_marker_slot()];
	channel_t ch;
	*s = (radio_shown_t){ 0 };
	if (p->kind == QUICKWATCH_VFO) {
		s->id = codeplug_vfo_id(p->rx_hz, p->rx_hz, p->mode);
	} else if (p->kind == QUICKWATCH_CHANNEL) {
		s->number = p->number;
		if (!v->vfo && p->number == v->channel_number) {
			// The bars name the record, the strip and a call the channel loaded: with two different ones the
			// screen names neither, and the press only loads the record (id 0)
			if (v->locked != RADIO_LOCK_NONE ||
			    (codeplug_channel(p->number, &ch) && codeplug_channel_id(&ch) == v->ch_id))
				s->id = v->ch_id;
		} else if (codeplug_channel(p->number, &ch)) {
			s->id = codeplug_channel_id(&ch);
		}
	}
}

static void qw_pin_name(const quickwatch_pin_t *p, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (p->kind == QUICKWATCH_VFO) {
		sb_freq(&b, p->rx_hz);
		return;
	}
	channel_t ch;
	if (qw_slot_channel(p, &ch)) {
		const char *name = ch.name;
		size_t n = 0;
		while (name[n] != 0 && n < 9 && n + 1 < cap)
			n++;
		memcpy(out, name, n);
		out[n] = 0;
		return;
	}
	sb_str(&b, TR(QUICKWATCH_LABEL_MISSING, "Missing"));
}

static bool qw_pin_missing(const quickwatch_pin_t *p)
{
	channel_t ch;
	return p->kind == QUICKWATCH_CHANNEL && !qw_slot_channel(p, &ch);
}

static uint8_t qw_pin_mode(const quickwatch_pin_t *p)
{
	if (p->kind == QUICKWATCH_VFO)
		return p->mode;
	channel_t ch;
	if (qw_slot_channel(p, &ch))
		return ch.mode;
	return RADIO_MODE_FM;
}

static void qw_draw_fade_mono(int x, int y, int w, int h, uint8_t age, color_t c)
{
	for (int py = 0; py < h; py++) {
		for (int px = 0; px < w; px++) {
			bool on = age == QW_FADE_RECENT ? ((x + px + y + py) & 1) == 0
							: ((px & 1) == 0 && (py & 1) == 0);
			if (on)
				gfx_pixel(x + px, y + py, c);
		}
	}
}

static void qw_layout(qw_layout_t *out, int y0)
{
	const ui_layout_t *L = &ui_layout;
	int h = gfx_height();
	out->y0 = y0;
	out->hint_h = ui_st.hints ? L->small->h + 1 : 0;
	out->free_h = h - y0 - out->hint_h;
	if (out->free_h < 5)
		out->free_h = 5;
	out->rows = qw.count > 0 ? (int)qw.count : 1;
	if (qw.count > 0 && qw.count < QUICKWATCH_MAX)
		out->rows++;	// Add channel row under the filled slots
	if (out->rows > QUICKWATCH_MAX)
		out->rows = QUICKWATCH_MAX;
	out->two_line = h >= QW_SMALL_MIN_H && qw.count > 0 && qw.count <= 3;
	// 128x64: five one-line rows at the tiny font. A 11 px minimum overflows the 47 px free
	if (h <= 64)
		out->row_h = L->tiny->h;
	else
		out->row_h = L->tiny->h + 5;
	if (out->two_line)
		out->row_h = 2 * L->tiny->h + 4;
	if (h > 64 && out->row_h < 11)
		out->row_h = 11;
	// One-line rows stay short. Two-line rows need both tiny lines (8x16 on the 240 px class).
	if (!out->two_line && out->row_h > 28)
		out->row_h = 28;
	out->bars_h = out->rows * out->row_h;
	out->ptt_h = L->small->h + 2;
	// Last heard: tall list under slots; 160x128 one line; 128x64 a second page
	if (h >= 200)
		out->lh = QW_LH_LIST;
	else if (h >= QW_SMALL_MIN_H)
		out->lh = QW_LH_LINE;
	else if (h <= 64)
		out->lh = QW_LH_PAGE;
	else
		out->lh = QW_LH_NONE;
	int reserve = h <= 64 ? 0 : out->ptt_h;
	if (out->lh == QW_LH_LINE)
		reserve += L->tiny->h + 1;
	else if (out->lh == QW_LH_LIST)
		reserve += L->small->h + 2 + 3 * (2 * L->small->h);
	if (out->free_h - reserve > out->bars_h) {
		int grow = (out->free_h - reserve) / (out->rows > 0 ? out->rows : 1);
		int grow_max = out->two_line ? 2 * L->tiny->h + 8 : 28;
		if (grow > grow_max)
			grow = grow_max;
		if (grow > out->row_h) {
			out->row_h = grow;
			out->bars_h = out->rows * out->row_h;
		}
	}
}

static void qw_draw_ptt_line(int y, uint8_t ptt)
{
	const ui_layout_t *L = &ui_layout;
	char name[16], nfit[16];
	const quickwatch_pin_t *p = (ptt < QUICKWATCH_MAX && qw.pin[ptt].kind != QUICKWATCH_EMPTY)
					    ? &qw.pin[ptt] : NULL;
	gfx_text(L->tiny, 0, y, TR(QUICKWATCH_PTT_LABEL, "PTT"), ui_col.dim);
	int x = gfx_text_width(L->tiny, TR(QUICKWATCH_PTT_LABEL, "PTT")) + L->tiny->w;
	if (p != NULL) {
		qw_pin_name(p, name, sizeof name);
		gfx_text(L->small, x, y - (L->small->h - L->tiny->h) / 2, ">", ui_col.fg);
		x += L->small->w + 2;
		gfx_text_fit_end(L->small, name, gfx_width() - x - 1, nfit, sizeof nfit);
		gfx_text(L->small, x, y - (L->small->h - L->tiny->h) / 2, nfit, ui_col.fg);
	}
}

#if !CONFIG_LAST_HEARD
static void qw_heard_who(const radio_scan_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	const char *caller = e->caller;
#if CONFIG_P25
	if (e->mode == RADIO_MODE_P25 && e->caller_id != 0)
		caller = ui_svc_p25_name(e->caller_id);
#endif
	if (caller != NULL && *caller)
		sb_str(&b, caller);
	else if (e->caller_id != 0)
		sb_u32(&b, e->caller_id, 1);
	else
		sb_str(&b, "-");
}

#if QW_LH_HAS_LINE
static void qw_heard_tg_or_mode(const radio_scan_heard_t *e, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (e->tg != 0) {
		sb_str(&b, "TG ");
		sb_u32(&b, e->tg, 1);
	} else if (e->caller[0] != '\0' || e->caller_id != 0) {
		sb_str(&b, ui_mode_name(e->mode));
	}
}
#endif

#endif

static void qw_slot_subline(uint8_t i, char *out, size_t cap, uint32_t now)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	const quickwatch_pin_t *p = &qw.pin[i];
	if (p->kind == QUICKWATCH_VFO || qw_pin_missing(p) || qw.sig[i].heard_ms == 0) {
		sb_freq(&b, p->kind == QUICKWATCH_VFO ? p->rx_hz : 0);
		if (p->kind == QUICKWATCH_CHANNEL) {
			channel_t ch;
			if (codeplug_channel(p->number, &ch)) {
				sb_init(&b, out, cap);
				sb_freq(&b, ch.rx_hz);
			}
		}
		if (out[0] != '\0')
			sb_chr(&b, ' ');
		sb_str(&b, ui_mode_name(qw_pin_mode(p)));
		return;
	}
	// Prefer last caller from the shared store matching this channel number
	bool found = false;
#if CONFIG_LAST_HEARD
	static last_heard_t e;		// static: not on the UI task's stack
	for (unsigned n = 0; n < LAST_HEARD_MAX; n++) {
		if (!ui_svc_last_heard(n, &e))
			break;
#else
	const radio_view_t *v = ui_view();
	radio_scan_heard_t e;
	for (unsigned n = 0; n < ui_scan_heard_count(v); n++) {
		if (!ui_svc_scan_heard(n, &e))
			break;
#endif
		if (p->kind == QUICKWATCH_CHANNEL && e.number == p->number) {
			found = true;
			break;
		}
	}
	if (found) {
		char who[24], age[12];
		sbuf_t ab;
		sb_init(&ab, age, sizeof age);
#if CONFIG_LAST_HEARD
		ui_lh_who(&e, who, sizeof who);
		sb_age_short(&ab, last_heard_age(&e, now));
#else
		qw_heard_who(&e, who, sizeof who);
		if (e.noted_ms != 0 && now >= e.noted_ms)
			sb_age_short(&ab, now - e.noted_ms);
#endif
		sb_str(&b, who);
		if (age[0] != '\0') {
			sb_chr(&b, ' ');
			sb_str(&b, age);
		}
		return;
	}
	sb_freq(&b, 0);
	channel_t ch;
	if (p->kind == QUICKWATCH_CHANNEL && codeplug_channel(p->number, &ch)) {
		sb_init(&b, out, cap);
		sb_freq(&b, ch.rx_hz);
	}
	sb_chr(&b, ' ');
	sb_str(&b, ui_mode_name(qw_pin_mode(p)));
}

#if QW_LH_HAS_LINE
static void qw_draw_heard_line(int y, uint32_t now)
{
	const ui_layout_t *L = &ui_layout;
	char who[24], tg[16], age[12], line[48];
	sbuf_t ab;
	sb_init(&ab, age, sizeof age);
#if CONFIG_LAST_HEARD
	static last_heard_t e;		// static: not on the UI task's stack
	if (!ui_lh_entry(0, &e))
		return;
	ui_lh_who(&e, who, sizeof who);
	ui_lh_group(&e, tg, sizeof tg);
	sb_age_short(&ab, last_heard_age(&e, now));
#else
	const radio_view_t *v = ui_view();
	radio_scan_heard_t e;
	if (ui_scan_heard_count(v) == 0 || !ui_svc_scan_heard(0, &e))
		return;
	qw_heard_who(&e, who, sizeof who);
	qw_heard_tg_or_mode(&e, tg, sizeof tg);
	if (e.noted_ms != 0 && now >= e.noted_ms)
		sb_age_short(&ab, now - e.noted_ms);
#endif
	sbuf_t b;
	sb_init(&b, line, sizeof line);
	sb_str(&b, TR(QUICKWATCH_HEARD_PREFIX, "Heard"));
	sb_chr(&b, ' ');
	sb_str(&b, who);
	if (tg[0] != '\0') {
		sb_chr(&b, ' ');
		sb_str(&b, tg);
	}
	if (age[0] != '\0') {
		sb_chr(&b, ' ');
		sb_str(&b, age);
		sb_str(&b, TR(PART_AGO, " ago"));
	}
	gfx_text(L->tiny, 0, y, line, ui_col.dim);
}
#endif

#if QW_LH_HAS_LIST
static void qw_draw_heard_list(int y, int bottom, uint32_t now)
{
	const ui_layout_t *L = &ui_layout;
	int w = gfx_width();
	gfx_hline(0, y, w, ui_col.line);
	y += 2;
	gfx_text(L->tiny, 0, y, TR(SCAN_LABEL_LAST_HEARD, "Last heard"), ui_col.dim);
	y += L->tiny->h + 2;
#if CONFIG_LAST_HEARD
	(void)now;
	ui_lh_draw_rows(y, bottom, false);
#else
	const radio_view_t *v = ui_view();
	const font_t *f = L->small;
	unsigned n = ui_scan_heard_count(v);
	unsigned sel = ui_scan_heard_row(v, ui_st.scan_sel);
	int rh = 2 * f->h;
	static radio_scan_heard_t e;
	for (unsigned i = 0; i < n && y + rh <= bottom; i++, y += rh) {
		if (!ui_svc_scan_heard(i, &e))
			break;
		bool focus = qw_lh_focus && i == sel;
		color_t fg = ui_col.fg, sub = ui_col.dim;
		if (focus) {
			gfx_fill(0, y, w, rh, ui_col.focus);
			fg = sub = gfx_bpp() == 1 ? ui_col.bg : ui_col.focus_fg;
		}
		char ch_name[CODEPLUG_NAME_LEN + 1], who[24], tg[16], age[12], fit[48], line[48];
		const char *channel = codeplug_channel_name(e.number, ch_name) ? ch_name : "";
		qw_heard_who(&e, who, sizeof who);
		qw_heard_tg_or_mode(&e, tg, sizeof tg);
		sbuf_t ab;
		sb_init(&ab, age, sizeof age);
		if (e.noted_ms != 0 && now >= e.noted_ms)
			sb_age_short(&ab, now - e.noted_ms);
		int aw = gfx_text_width(L->tiny, age);
		gfx_text_fit_end(f, channel, w - 2, fit, sizeof fit);
		gfx_text(f, 1, y, fit, fg);
		sbuf_t b;
		sb_init(&b, line, sizeof line);
		sb_str(&b, who);
		if (tg[0] != '\0') {
			sb_str(&b, "  ");
			sb_str(&b, tg);
		}
		int sub_w = w - 2 - (aw > 0 ? aw + 1 : 0);
		gfx_text_fit_end(f, line, sub_w, fit, sizeof fit);
		gfx_text(f, 1, y + f->h, fit, who[0] == '-' ? (focus ? fg : ui_col.line) : sub);
		if (aw > 0)
			gfx_text(L->tiny, w - aw - 1, y + f->h + (f->h - L->tiny->h) / 2, age, sub);
	}
#endif
}
#endif

#if QW_LH_FOCUS
// 128x64: Last heard is its own page, one line per entry (ADR 015)
static void qw_draw_heard_page(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	int w = gfx_width();
	int h = gfx_height();
	const font_t *f = L->tiny;
	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, TR(SCAN_LABEL_LAST_HEARD, "Last heard"), NULL);
	unsigned n = ui_scan_heard_count(v);
	unsigned sel = ui_scan_heard_row(v, ui_st.scan_sel);
	int rh = f->h;
	int bottom = ui_st.hints ? L->hint_y : h;
	int vis = (bottom > y && rh > 0) ? (bottom - y) / rh : 1;
	if (vis < 1)
		vis = 1;
	unsigned first = 0;
	if (n > (unsigned)vis && sel >= (unsigned)vis)
		first = sel - (unsigned)vis + 1u;
	static radio_scan_heard_t e;
	for (unsigned i = first; i < n && y + rh <= bottom; i++, y += rh) {
		if (!ui_svc_scan_heard(i, &e))
			break;
		bool focus = i == sel;
		color_t fg = ui_col.fg, sub = ui_col.dim;
		if (focus) {
			gfx_fill(0, y, w, rh, ui_col.focus);
			fg = sub = gfx_bpp() == 1 ? ui_col.bg : ui_col.focus_fg;
		}
		char ch_name[CODEPLUG_NAME_LEN + 1], who[24], tg[16], fit[48], line[48];
		const char *channel = codeplug_channel_name(e.number, ch_name) ? ch_name : "";
		qw_heard_who(&e, who, sizeof who);
		qw_heard_tg_or_mode(&e, tg, sizeof tg);
		sbuf_t b;
		sb_init(&b, line, sizeof line);
		sb_str(&b, channel);
		if (who[0] != '\0') {
			if (line[0] != '\0')
				sb_chr(&b, ' ');
			sb_str(&b, who);
		}
		if (tg[0] != '\0') {
			if (line[0] != '\0')
				sb_chr(&b, ' ');
			sb_str(&b, tg);
		}
		gfx_text_fit_end(f, line, w - 2, fit, sizeof fit);
		gfx_text(f, 1, y, fit, who[0] == '-' ? (focus ? fg : ui_col.line) : (focus ? fg : sub));
	}
	ui_draw_hint(TR(QUICKWATCH_HINT_LH, "OK menu  Up slots"), false);
}
#endif

#if CONFIG_LAST_HEARD
#define QW_LH_ANY(v)	(ui_lh_count() != 0)
#else
#define QW_LH_ANY(v)	(ui_scan_heard_count(v) != 0)
#endif

static uint8_t qw_marker_slot(void)
{
	if (qw.ptt_at < QUICKWATCH_MAX && qw.pin[qw.ptt_at].kind != QUICKWATCH_EMPTY)
		return qw.ptt_at;
	int first = quickwatch_first_filled(&qw, 0);
	return first >= 0 ? (uint8_t)first : 0;
}

static void qw_set_marker(uint8_t slot, bool guard)
{
	if (slot >= QUICKWATCH_MAX || qw.pin[slot].kind == QUICKWATCH_EMPTY || ui_locked())
		return;
	qw.ptt_at = slot;
	if (guard)
		radio_req_quickwatch_marker(slot);
	else
		radio_req_quickwatch_goto(slot);
}

static int qw_next_filled(uint8_t from, int dir)
{
	if (qw.count == 0)
		return -1;
	uint8_t i = from < QUICKWATCH_MAX ? from : 0;
	for (uint8_t n = 0; n < QUICKWATCH_MAX; n++) {
		if (dir > 0)
			i = (uint8_t)((i + 1u) % QUICKWATCH_MAX);
		else
			i = (uint8_t)((i + QUICKWATCH_MAX - 1u) % QUICKWATCH_MAX);
		if (qw.pin[i].kind != QUICKWATCH_EMPTY)
			return (int)i;
	}
	return -1;
}

static bool qw_on_call(const radio_view_t *v)
{
	return v->scan == SCAN_QUICK &&
	       (v->scan_phase == SCAN_PH_HOLD || v->scan_phase == SCAN_PH_RESUME ||
		v->state == RS_RX || v->state == RS_TX);
}

static void qw_open_picker(bool set_mode)
{
	qw_pick_set = set_mode;
	ui_push(SCR_QUICKWATCH_ZONE, 0);
}

static void qw_draw_bars(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	qw_refresh();
	uint32_t now = ui_st.now_ms != 0 ? ui_st.now_ms : hal_millis();
	int w = gfx_width();
	int h = gfx_height();
#if QW_LH_FOCUS
	if (h <= 64 && qw_lh_focus) {
		qw_draw_heard_page();
		return;
	}
#endif
	gfx_clear(ui_col.bg);
	int y0 = ui_draw_top(v, &ui_st, TR(QUICKWATCH_TITLE, "Quick Watch"), NULL);
	const char *mode_pill = qw.held ? TR(QUICKWATCH_MODE_HOLD, "HOLD") : TR(QUICKWATCH_MODE_AUTO, "AUTO");
	int ph = L->small->h;
	int pw = gfx_text_width(L->small, mode_pill) + 4;
	color_t apfg = qw.held ? ui_col.fg : ui_col.idle_fg;
	color_t apbg = qw.held ? ui_col.warn : ui_col.idle;
	if (apfg == apbg)	// high contrast: idle pill would vanish
		apfg = ui_col.pill_dark_fg;
	// Tall panels put AUTO/HOLD on the title row; short panels put it on the strip
	int pill_y = gfx_height() >= UI_TALL_PX ? L->strip_h + 1 : 1;
	gfx_pill(L->small, w - pw - 1, pill_y, ph > 2 ? ph - 2 : ph, mode_pill, apfg, apbg);

	qw_layout(&qw_lay, y0);
	qw_lay_ok = true;
	const qw_layout_t *lay = &qw_lay;

	// Color fade shades: keep them in the 4 bpp palette so AA edge grays do not steal them
	color_t fade_recent = gfx_blend(ui_col.rx, ui_col.bg, 1, 2);	// ~50% toward bg
	color_t fade_older = gfx_blend(ui_col.rx, ui_col.bg, 3, 4);	// ~75% toward bg
	if (gfx_bpp() > 1) {
		color_t keep[8] = {
			ui_col.rx, ui_col.fg, ui_col.line, ui_col.dim, ui_col.focus, ui_col.focus_fg,
			fade_recent, fade_older
		};
		gfx_palette_keep(keep, 8);
	}

	int name_w = w * 7 / 16;
	if (name_w < 40)
		name_w = 40;
	if (name_w > w - 12 * 3)
		name_w = w - 12 * 3;
	int meter_x = name_w;
	int meter_w = w - meter_x;
	int pitch = meter_w / QUICKWATCH_BAR_STEPS;
	if (pitch < 3)
		pitch = 3;
	int step_w = pitch > 1 ? pitch - 1 : 1;
	uint8_t ptt = qw_marker_slot();
	int name_x = L->tiny->w + 1;
	int row = 0;
	bool show_add = qw.count < QUICKWATCH_MAX;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw.pin[i].kind == QUICKWATCH_EMPTY)
			continue;
		int y = lay->y0 + row * lay->row_h;
		row++;
		if (y + lay->row_h > lay->y0 + lay->bars_h && qw.count > 3)
			break;
		int base = y + (lay->two_line ? L->tiny->h + 2 : lay->row_h - 2);
		char name[16], nfit[16], num[4], sub[32];
		const char *mode = ui_mode_name(qw_pin_mode(&qw.pin[i]));
		qw_pin_name(&qw.pin[i], name, sizeof name);
		num[0] = (char)('1' + i);
		num[1] = 0;
		int mode_w = gfx_text_width(L->tiny, mode);
		int mode_x = meter_x - mode_w - 2;
		int name_max = mode_x - name_x - 2;
		if (name_max < 3 * L->tiny->w)
			name_max = 3 * L->tiny->w;
		if (i == ptt && !qw_add_focus
#if QW_LH_FOCUS
		    && !qw_lh_focus
#endif
		    )
			gfx_text(L->tiny, 0, y + 1, ">", ui_col.fg);
		else
			gfx_text(L->tiny, 0, y + 1, num, ui_col.dim);
		gfx_text_fit_end(L->tiny, name, name_max, nfit, sizeof nfit);
		gfx_text(L->tiny, name_x, y + 1, nfit, qw_pin_missing(&qw.pin[i]) ? ui_col.warn : ui_col.fg);
		if (!lay->two_line && mode_x >= name_x + gfx_text_width(L->tiny, nfit) + 2)
			gfx_text(L->tiny, mode_x, y + 1, mode, ui_col.dim);
		if (lay->two_line) {
			qw_slot_subline(i, sub, sizeof sub, now);
			gfx_text_fit_end(L->tiny, sub, w - 2, nfit, sizeof nfit);
			gfx_text(L->tiny, name_x, y + L->tiny->h + 1, nfit, ui_col.dim);
		}

		uint8_t live = quickwatch_bar_steps_floor(qw.sig[i].live, qw.sig[i].floor);
		uint8_t peak = quickwatch_bar_steps_floor(qw.sig[i].peak, qw.sig[i].floor);
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		bool dim_live = qw.sig[i].live_dim != 0;
		if (qw.sig[i].live != 0)
			age = QW_FADE_NONE;	// live wins; history only above live
		int bar_h = lay->two_line ? L->tiny->h : lay->row_h;
		for (int s = 0; s < QUICKWATCH_BAR_STEPS; s++) {
			int x = meter_x + s * pitch;
			int sh = 2 + (s * (bar_h - 4)) / (QUICKWATCH_BAR_STEPS - 1);
			if (sh < 2)
				sh = 2;
			if (sh > bar_h - 2)
				sh = bar_h - 2;
			int sy = base - sh;
			if (s < (int)live) {
				if (dim_live && gfx_bpp() == 1)
					qw_draw_fade_mono(x, sy, step_w, sh, QW_FADE_OLDER, ui_col.rx);
				else
					gfx_fill(x, sy, step_w, sh, dim_live ? ui_col.dim : ui_col.rx);
			} else if (!dim_live && s < (int)peak && age != QW_FADE_NONE) {
				if (gfx_bpp() == 1) {
					qw_draw_fade_mono(x, sy, step_w, sh, age, ui_col.rx);
				} else {
					color_t c = age == QW_FADE_RECENT ? fade_recent : fade_older;
					gfx_fill(x, sy, step_w, sh, c);
				}
			} else {
				// Style A empty step: 2 px baseline dot
				int dx = step_w > 2 ? (step_w - 2) / 2 : 0;
				gfx_fill(x + dx, base - 1, step_w > 2 ? 2 : step_w, 1, ui_col.line);
			}
		}
		// Squelch tick under the meter: map channel squelch 0..9 onto the 12 steps
		int sql = (int)v->squelch * (QUICKWATCH_BAR_STEPS - 1) / 9;
		if (sql < 0)
			sql = 0;
		if (sql >= QUICKWATCH_BAR_STEPS)
			sql = QUICKWATCH_BAR_STEPS - 1;
		gfx_fill(meter_x + sql * pitch, base, step_w > 1 ? step_w : 1, 1, ui_col.fg);
	}
	if (qw.count == 0 || (show_add && row < QUICKWATCH_MAX + 1)) {
		int y = lay->y0 + row * lay->row_h;
		// 128x64 does not reserve a PTT line (qw_layout); keep that budget so Add still
		// follows four filled one-line slots (ADR 015 D3).
		int add_bottom = h - lay->hint_h;
		if (h > 64)
			add_bottom -= lay->ptt_h;
		if (y + L->small->h <= add_bottom) {
			if (qw_add_focus
#if QW_LH_FOCUS
			    && !qw_lh_focus
#endif
			    )
				gfx_text(L->tiny, 0, y + 2, ">", ui_col.fg);
			gfx_text(L->small, 2, y + 2, TR(QUICKWATCH_ROW_ADD, "Add channel..."),
				 qw_add_focus
#if QW_LH_FOCUS
				 && !qw_lh_focus
#endif
				 ? ui_col.fg : ui_col.dim);
		}
	}

	int y_ptt = lay->y0 + lay->bars_h + 1;
	if (y_ptt + lay->ptt_h <= h - lay->hint_h)
		qw_draw_ptt_line(y_ptt, ptt);

#if QW_LH_HAS_LINE
	int y_lh = y_ptt + lay->ptt_h;
	if (lay->lh == QW_LH_LINE && y_lh + L->tiny->h <= h - lay->hint_h)
		qw_draw_heard_line(y_lh, now);
#if QW_LH_HAS_LIST
	else if (lay->lh == QW_LH_LIST && QW_LH_ANY(v) && y_lh < h - lay->hint_h)
		qw_draw_heard_list(y_lh, h - lay->hint_h, now);
#endif
#endif

	const char *hint =
#if QW_LH_FOCUS
		qw_lh_focus ? TR(QUICKWATCH_HINT_LH, "OK menu  Up slots") :
#endif
		TR(QUICKWATCH_HINT_LIVE, "OK menu  Up/Down marker");
	ui_draw_hint(hint, false);
}

static bool qw_live_rx(const radio_view_t *v)
{
	return v->state == RS_RX;
}

#if GFX_MAX_ROWS > 64
#define QW_CYCLE_MS	2000u
#define QW_BIG_MIN_W	150	// colour panels; 128x64 keeps the one-line activity block

static char qw_big[49];
static char qw_cycle[UI_QW_CYCLE_MAX][UI_QW_CYCLE_LEN];
static uint8_t qw_cycle_n;
static uint32_t qw_call_key;
static uint32_t qw_call_ms;
static bool qw_was_live;
static char qw_cycle_shown[UI_QW_CYCLE_LEN];

#if CONFIG_YSF || CONFIG_M17
static uint32_t qw_hash_str(const char *s)
{
	uint32_t h = 2166136261u;
	while (*s)
		h = (h ^ (uint8_t)*s++) * 16777619u;
	return h;
}
#endif

static uint32_t qw_make_call_key(const radio_view_t *v)
{
	uint32_t key = v->ch.mode;
#if CONFIG_DMR
	if (v->ch.mode == RADIO_MODE_DMR)
		return key ^ v->dmr.call.src;
#endif
#if CONFIG_P25
	if (v->ch.mode == RADIO_MODE_P25)
		return key ^ v->p25.src;
#endif
#if CONFIG_NXDN
	if (v->ch.mode == RADIO_MODE_NXDN)
		return key ^ v->nxdn.src;
#endif
#if CONFIG_YSF
	if (v->ch.mode == RADIO_MODE_YSF)
		return key ^ qw_hash_str(v->ysf.src);
#endif
#if CONFIG_M17
	if (v->ch.mode == RADIO_MODE_M17)
		return key ^ qw_hash_str(v->m17.src);
#endif
#if CONFIG_MDC1200_RX
	if (v->ch.mode == RADIO_MODE_FM)
		return key ^ v->mdc.source;
#endif
	return key;
}

static void qw_collect_call(const radio_view_t *v)
{
	qw_cycle_n = ui_qw_collect(v, qw_big, sizeof qw_big, &qw_cycle[0][0], UI_QW_CYCLE_LEN,
				   UI_QW_CYCLE_MAX, ui_st.alias_show);
}

static const char *qw_cycle_text(uint32_t now)
{
	uint8_t i = 0;
	if (qw_cycle_n == 0)
		return "";
	if (qw_cycle_n > 1) {
		uint32_t elapsed = now >= qw_call_ms ? now - qw_call_ms : 0;
		i = (uint8_t)((elapsed / QW_CYCLE_MS) % qw_cycle_n);
	}
	return qw_cycle[i];
}

static void qw_restart_cycle(const radio_view_t *v, uint32_t now)
{
	uint32_t key = qw_make_call_key(v);
	if (!qw_was_live || key != qw_call_key) {
		qw_call_key = key;
		qw_call_ms = now;
		qw_was_live = true;
		qw_cycle_shown[0] = 0;
	}
}

static void qw_draw_live_bar(int y, int h, uint8_t slot)
{
	int w = gfx_width();
	int x = w / 8;
	int bw = w - 2 * x;
	uint8_t live = slot < QUICKWATCH_MAX ?
		       quickwatch_bar_steps_floor(qw.sig[slot].live, qw.sig[slot].floor) : 0;
	gfx_fill(x, y, bw, h, ui_col.line);
	if (live != 0) {
		int fw = bw * live / QUICKWATCH_BAR_STEPS;
		gfx_fill(x, y, fw < 1 ? 1 : fw, h, qw.sig[slot].live_dim ? ui_col.dim : ui_col.rx);
	}
}

static void qw_center(const font_t *f, int y, const char *s, color_t c)
{
	char fit[49];
	int w = gfx_width();
	gfx_text_fit_end(f, s, w - 2, fit, sizeof fit);
	gfx_text(f, (w - gfx_text_width(f, fit)) / 2, y, fit, c);
}
#endif

static void qw_draw_caller(void)
{
	const radio_view_t *v = ui_view();
	const ui_layout_t *L = &ui_layout;
	int w = gfx_width();
	int pip_y;

	qw_refresh();
	gfx_clear(ui_col.bg);
#if GFX_MAX_ROWS > 64
	if (w >= QW_BIG_MIN_W && qw_live_rx(v)) {
		uint32_t now = ui_st.now_ms != 0 ? ui_st.now_ms : hal_millis();
		uint8_t slot = qw.at < QUICKWATCH_MAX ? qw.at : 0;
		char line[32];
		sbuf_t b;
		int strip_h = L->tiny->h + 4;
		int bar_h = gfx_height() >= UI_TALL_PX ? 12 : 8;
		int y_strip = L->hint_y - strip_h - 1;
		int y_bar = y_strip - bar_h - 3;
		int y_slot = y_bar - L->small->h - 2;
		int y_detail = y_slot - L->small->h - 1;
		int y0 = ui_draw_top(v, &ui_st, TR(QUICKWATCH_TITLE, "Quick Watch"), NULL) + 2;
		const char *detail;

		qw_collect_call(v);
		qw_restart_cycle(v, now);
		if (y_detail > y0 + L->small->h) {
#if CONFIG_CALLER_BIG && CONFIG_CALLER_DETAILS && CONFIG_DMR
			ui_draw_big_caller(qw_big[0] ? qw_big : "?", y0, y_detail - y0 - 2, ui_col.rx);
#else
			qw_center(gfx_text_width(L->large, qw_big) <= w ? L->large : L->medium, y0, qw_big, ui_col.rx);
#endif
		}
		detail = qw_cycle_text(now);
		if (detail[0] != '\0')
			qw_center(L->small, y_detail, detail, ui_col.fg);
		sb_init(&b, line, sizeof line);
		sb_str(&b, TR(QUICKWATCH_TITLE_SLOT, "Slot"));
		sb_chr(&b, ' ');
		sb_u32(&b, (uint32_t)slot + 1u, 1);
		if (slot < QUICKWATCH_MAX && qw.pin[slot].kind != QUICKWATCH_EMPTY) {
			char name[16];
			qw_pin_name(&qw.pin[slot], name, sizeof name);
			sb_str(&b, "  ");
			sb_str(&b, name);
		}
		qw_center(L->tiny, y_slot, line, ui_col.dim);
		qw_draw_live_bar(y_bar, bar_h, slot);
		pip_y = y_strip;
	} else
#endif
	{
#if GFX_MAX_ROWS > 64
		qw_was_live = false;
		qw_call_key = 0;
#endif
		ui_draw_top(v, &ui_st, TR(QUICKWATCH_TITLE, "Quick Watch"), NULL);
		ui_draw_activity(v, &ui_st);
		pip_y = L->hint_y - (L->tiny->h + 6);
		if (pip_y <= L->activity_y)
			pip_y = -1;
	}
	if (pip_y >= 0)
		ui_quickwatch_draw_pips(0, pip_y, w);
	ui_draw_hint(TR(QUICKWATCH_HINT_CALL, "Up/Down slot  OK menu"), false);
}

static void qw_live_draw(void)
{
	if (qw_on_call(ui_view()))
		qw_draw_caller();
	else
		qw_draw_bars();
}

static bool qw_lh_available(void)
{
#if CONFIG_LAST_HEARD
	return ui_lh_count() != 0;
#elif !QW_LH_HAS_LIST
	return false;
#else
	if (!qw_lay_ok) {
		qw_layout(&qw_lay, qw_content_y0());
		qw_lay_ok = true;
	}
	return (qw_lay.lh == QW_LH_LIST || qw_lay.lh == QW_LH_PAGE) &&
	       ui_scan_heard_count(ui_view()) != 0;
#endif
}

static int qw_last_filled(void)
{
	for (int i = QUICKWATCH_MAX - 1; i >= 0; i--) {
		if (qw.pin[i].kind != QUICKWATCH_EMPTY)
			return i;
	}
	return -1;
}

static void qw_lh_enter(void)
{
#if CONFIG_LAST_HEARD
	ui_push(SCR_LAST_HEARD, 0);	// Back returns to the slots as they are
#endif
#if QW_LH_FOCUS
	qw_lh_from_add = qw_add_focus;
	qw_add_focus = false;
	qw_lh_focus = true;
	ui_st.scan_sel = ui_view()->scan_heard[0];
#endif
}

static void qw_lh_leave(void)
{
#if QW_LH_FOCUS
	qw_lh_focus = false;
	if (qw_lh_from_add && qw.count < QUICKWATCH_MAX)
		qw_add_focus = true;
	qw_lh_from_add = false;
#endif
}

static void qw_mark(int slot, bool guard)
{
	if (slot >= 0)
		qw_set_marker((uint8_t)slot, guard);
}

// Slot list cursor: filled slots, then Add, then Last heard when the list is shown
static void qw_slot_step(int dir)
{
	if (dir > 0) {
		if (qw_add_focus) {
			if (qw_lh_available())
				qw_lh_enter();
			else if (qw.count != 0) {
				qw_add_focus = false;
				qw_mark(quickwatch_first_filled(&qw, 0), true);
			}
		} else if (qw.count == 0) {
			if (qw_lh_available())
				qw_lh_enter();
		} else if (qw_marker_slot() == (uint8_t)qw_last_filled()) {
			if (qw.count < QUICKWATCH_MAX)
				qw_add_focus = true;
			else if (qw_lh_available())
				qw_lh_enter();
			else
				qw_mark(quickwatch_first_filled(&qw, 0), true);
		} else {
			qw_mark(qw_next_filled(qw_marker_slot(), 1), true);
		}
		return;
	}
	if (qw_add_focus) {
		qw_add_focus = false;
		qw_mark(qw_last_filled(), true);
	} else if (qw.count != 0 && qw_marker_slot() == (uint8_t)quickwatch_first_filled(&qw, 0)) {
		qw_mark(qw_last_filled(), true);	// wrap
	} else if (qw.count != 0) {
		qw_mark(qw_next_filled(qw_marker_slot(), -1), true);
	}
}

static bool qw_ptt_blocked(uint8_t scr)
{
	if (qw.count == 0
#if QW_LH_FOCUS
	    || qw_lh_focus
#endif
	    )
		return true;
	if (scr == SCR_QUICKWATCH_ZONE || scr == SCR_QUICKWATCH_CH
#if QW_LH_FOCUS || CONFIG_LAST_HEARD
	    || scr == SCR_QUICKWATCH_LH
#endif
	    )
		return true;
	uint8_t mark = qw_marker_slot();
	return qw.pin[mark].kind != QUICKWATCH_EMPTY && qw_pin_missing(&qw.pin[mark]);
}

static void qw_ptt_gate(bool *gated, bool inhibit)
{
	if (inhibit == *gated)
		return;
	radio_req_quickwatch_ptt_gate(inhibit);
	*gated = inhibit;
}

static bool qw_live_key(const input_event_t *ev)
{
	if (ev->gesture != GESTURE_PRESS && ev->gesture != GESTURE_LONG && ev->gesture != GESTURE_REPEAT)
		return false;
	qw_refresh();
	if (!qw_lay_ok) {
		qw_layout(&qw_lay, qw_content_y0());
		qw_lay_ok = true;
	}
	const radio_view_t *v = ui_view();

	if (ev->action == ACT_BACK) {
#if QW_LH_FOCUS
		if (qw_lh_focus)
			qw_lh_leave();	// A6: Back on the Last heard page returns to the slots
#endif
		return true;	// ADR 015 D1: Back in the slot list does nothing
	}

	if (ev->gesture == GESTURE_LONG && ev->action == ACT_SELECT) {
		ui_push(SCR_QUICK, 0);
		return true;
	}

	int digit = (ev->action >= ACT_DIGIT_1 && ev->action <= ACT_DIGIT_5 && ev->gesture == GESTURE_PRESS)
			    ? (int)(ev->action - ACT_DIGIT_0) : -1;
#if CONFIG_HOME_KEYS
	if (digit >= 0 && ui_svc_setting_get(UI_SET_HOME_KEYS) == 1)
		return false;	// Number keys Shortcuts: Home functions run on this resting view
#endif
	if (digit >= 1 && digit <= QUICKWATCH_MAX) {
		uint8_t slot = (uint8_t)(digit - 1);
		if (qw.pin[slot].kind != QUICKWATCH_EMPTY) {
			qw_lh_leave();
			qw_add_focus = false;
			if (qw_on_call(v))
				qw_set_marker(slot, false);
			else
				qw_set_marker(slot, true);
		}
		return true;
	}

	if ((ev->gesture == GESTURE_PRESS && (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN)) ||
	    ev->action == ACT_ENC_STEP) {
		int dir = ev->action == ACT_ENC_STEP ? (ev->value > 0 ? 1 : -1) :
			  ev->action == ACT_NAV_DOWN ? 1 : -1;
#if QW_LH_FOCUS
		if (qw_lh_focus) {
			unsigned n = ui_scan_heard_count(v);
			unsigned row = ui_scan_heard_row(v, ui_st.scan_sel);
			if (dir < 0) {
				if (row == 0)
					qw_lh_leave();	// Up from the top returns to the slots
				else
					ui_st.scan_sel = v->scan_heard[row - 1u];
			} else if (row + 1u < n) {
				ui_st.scan_sel = v->scan_heard[row + 1u];
			}
			return true;
		}
#endif
		// During a call: step from the tuned slot (Hold can leave the marker elsewhere)
		if (qw_on_call(v)) {
			uint8_t from = qw.at < QUICKWATCH_MAX && qw.pin[qw.at].kind != QUICKWATCH_EMPTY
					       ? qw.at : qw_marker_slot();
			qw_mark(qw_next_filled(from, dir), false);
			return true;
		}
		qw_slot_step(dir);
		return true;
	}

	if (ev->gesture == GESTURE_PRESS && ev->action == ACT_SELECT) {
#if QW_LH_FOCUS
		if (qw_lh_focus) {
			ui_push(SCR_QUICKWATCH_LH, 0);
			return true;
		}
#endif
		if (qw.count == 0 || qw_add_focus) {
			qw_open_picker(false);
			return true;
		}
		qw_menu_slot = qw_marker_slot();
		ui_push(SCR_QUICKWATCH_MENU, qw_menu_slot);
		return true;
	}
	return false;
}

static void qw_live_enter(void)
{
	qw_refresh();
#if !CONFIG_LAST_HEARD
	ui_st.scan_sel = 0;
#endif
	qw_add_focus = qw.count == 0;
#if QW_LH_FOCUS
	qw_lh_focus = false;
	qw_lh_from_add = false;
#endif
	radio_req_quickwatch_freeze(false);
}

const ui_scr_def_t ui_quickwatch_live_screen = {
	.name = "quickwatch-live", .flags = SF_FIELD,
	.draw = qw_live_draw, .key = qw_live_key, .enter = qw_live_enter,
};

// --- Slot menu (ADR 015 D4) ---

static uint16_t qw_menu_count(void) { return QW_MENU_N; }

static void qw_menu_item(uint16_t i, ui_item_t *it)
{
	qw_refresh();
	item_num_set(it, (uint16_t)(i + 1u));
	bool held_here = qw.held && qw.ptt_at == qw_menu_slot;
	switch (i) {
	case QW_MENU_HOLD:
		str_copy(it->label, sizeof it->label,
			 held_here ? TR(QUICKWATCH_ROW_RELEASE, "Release hold")
				   : TR(QUICKWATCH_ROW_HOLD, "Hold here"));
		break;
	case QW_MENU_SET:
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_SET, "Set channel..."));
		break;
	case QW_MENU_ADD:
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_ADD, "Add channel..."));
		if (qw.count >= QUICKWATCH_MAX)
			it->flags |= UI_ITEM_DIM;
		break;
	case QW_MENU_UP:
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_MOVE_UP, "Move up"));
		break;
	case QW_MENU_DOWN:
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_MOVE_DOWN, "Move down"));
		break;
	case QW_MENU_CLEAR:
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_CLEAR_SLOT, "Clear slot"));
		break;
	default:
		break;
	}
}

static void qw_menu_select(uint16_t i, bool hold)
{
	(void)hold;
	qw_refresh();
	uint8_t slot = qw_menu_slot;
	switch (i) {
	case QW_MENU_HOLD:
		if (qw.held && qw.ptt_at == slot) {
			radio_req_quickwatch_hold(false);
			qw.held = false;
		} else {
			radio_req_quickwatch_marker(slot);
			radio_req_quickwatch_hold(true);
			qw.ptt_at = slot;
			qw.held = true;
		}
		ui_pop();
		break;
	case QW_MENU_SET:
		qw_open_picker(true);
		break;
	case QW_MENU_ADD:
		if (!qw_full())
			qw_open_picker(false);
		break;
	case QW_MENU_UP: {
		int prev = qw_next_filled(slot, -1);
		if (prev >= 0 && (uint8_t)prev != slot) {
			radio_req_quickwatch_swap(slot, (uint8_t)prev);
			(void)quickwatch_swap(&qw, slot, (uint8_t)prev);
			qw_persist_local();
			qw_menu_slot = (uint8_t)prev;
		}
		ui_pop();
		break;
	}
	case QW_MENU_DOWN: {
		int next = qw_next_filled(slot, 1);
		if (next >= 0 && (uint8_t)next != slot) {
			radio_req_quickwatch_swap(slot, (uint8_t)next);
			(void)quickwatch_swap(&qw, slot, (uint8_t)next);
			qw_persist_local();
			qw_menu_slot = (uint8_t)next;
		}
		ui_pop();
		break;
	}
	case QW_MENU_CLEAR:
		radio_req_quickwatch_unpin_at(slot);
		(void)quickwatch_unpin_at(&qw, slot);
		qw_persist_local();
		radio_req_quickwatch_hold(false);
		qw.held = false;
		ui_pop();
		if (qw.count == 0 && ui_view()->scan == SCAN_QUICK) {
			radio_req_scan(RSCAN_CANCEL);	// empty: no scan
			ui_st.scanning = false;
		}
		ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
		break;
	default:
		break;
	}
}

static void qw_menu_enter(void)
{
	qw_menu_slot = (uint8_t)ui_frame()->arg;
	if (qw_menu_slot >= QUICKWATCH_MAX)
		qw_menu_slot = qw_marker_slot();
}

const ui_scr_def_t ui_quickwatch_menu_screen = {
	.name = "quickwatch-menu", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(QUICKWATCH_TITLE_SLOT, "Slot"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_menu_count, .item = qw_menu_item, .select = qw_menu_select, .enter = qw_menu_enter,
};

// --- Zone → channel picker with VFO row ---

static uint16_t qw_zone_count(void)
{
	return (uint16_t)(codeplug_zone_count() + 1u);	// last row: VFO
}

static void qw_zone_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	uint16_t nz = codeplug_zone_count();
	if (i >= nz) {
		str_copy(it->label, sizeof it->label, tr(TRX(QUICKWATCH_LABEL_VFO, "VFO")));
		const radio_view_t *v = ui_view();
		sbuf_t b;
		sb_init(&b, it->value, sizeof it->value);
		sb_freq(&b, v->ch.rx_hz);
		return;
	}
	zone_t z;
	if (codeplug_zone(i, &z))
		str_copy(it->label, sizeof it->label, z.name);
}

// A slot filled: back to the slots, scanning
static void qw_picked(void)
{
	while (ui_frame() != NULL && ui_frame()->scr != SCR_QUICKWATCH_LIVE && ui_frame()->scr != SCR_HOME)
		ui_pop();
	if (!ui_quickwatch_active())
		(void)qw_start_scan();
}

static void qw_zone_select(uint16_t i, bool hold)
{
	(void)hold;
	uint16_t nz = codeplug_zone_count();
	if (i >= nz) {
		const radio_view_t *v = ui_view();
		int dup = quickwatch_find_vfo(&qw, v->ch.rx_hz);
		if (dup >= 0) {
			qw_toast_already(dup);
			return;
		}
		if (qw_pick_set) {
			radio_req_quickwatch_set_vfo(qw_menu_slot, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
			(void)quickwatch_set_vfo(&qw, qw_menu_slot, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
			qw_persist_local();
		} else if (qw_full()) {
			return;
		} else {
			qw_pin_vfo(v);
		}
		qw_picked();
		return;
	}
	qw_pick_zone = i;
	ui_push(SCR_QUICKWATCH_CH, i);
}

const ui_scr_def_t ui_quickwatch_zone_screen = {
	.name = "quickwatch-zone", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(QUICKWATCH_TITLE_ZONE, "Zone"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_zone_count, .item = qw_zone_item, .select = qw_zone_select,
};

static zone_t qw_ch_zone;

static uint16_t qw_ch_count(void)
{
	if (!codeplug_zone(qw_pick_zone, &qw_ch_zone))
		return 0;
	return qw_ch_zone.count;
}

static void qw_ch_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	if (i >= qw_ch_zone.count)
		return;
	uint16_t num = qw_ch_zone.channels[i];
	char name[CODEPLUG_NAME_LEN + 1];
	if (codeplug_channel_name(num, name))
		str_copy(it->label, sizeof it->label, name);
	else {
		sbuf_t b;
		sb_init(&b, it->label, sizeof it->label);
		sb_chr(&b, '#');
		sb_u32(&b, num, 1);
	}
	int at = quickwatch_find_channel(&qw, num);
	if (at >= 0) {
		sbuf_t b;
		sb_init(&b, it->value, sizeof it->value);
		sb_str(&b, TR(QUICKWATCH_VALUE_SLOT, "Slot "));
		sb_u32(&b, (uint32_t)at + 1u, 1);
		it->flags |= UI_ITEM_DIM;
	}
}

static void qw_ch_enter(void)
{
	qw_pick_zone = (uint16_t)ui_frame()->arg;
	(void)codeplug_zone(qw_pick_zone, &qw_ch_zone);
}

static void qw_ch_select(uint16_t i, bool hold)
{
	(void)hold;
	if (!codeplug_zone(qw_pick_zone, &qw_ch_zone) || i >= qw_ch_zone.count)
		return;
	uint16_t num = qw_ch_zone.channels[i];
	int dup = quickwatch_find_channel(&qw, num);
	if (dup >= 0 && !(qw_pick_set && (uint8_t)dup == qw_menu_slot)) {
		qw_toast_already(dup);
		return;
	}
	if (qw_pick_set) {
		radio_req_quickwatch_set_channel(qw_menu_slot, qw_pick_zone, i, num);
		(void)quickwatch_set_channel(&qw, qw_menu_slot, qw_pick_zone, i, num);
		qw_persist_local();
	} else if (qw_full()) {
		return;
	} else {
		(void)qw_pin_channel(qw_pick_zone, i, num);
	}
	qw_picked();
	ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
}

const ui_scr_def_t ui_quickwatch_ch_screen = {
	.name = "quickwatch-ch", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(QUICKWATCH_TITLE_CHANNEL, "Channel"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_ch_count, .item = qw_ch_item, .select = qw_ch_select, .enter = qw_ch_enter,
};

#if QW_LH_FOCUS || CONFIG_LAST_HEARD
// --- Last heard entry menu ---

#if CONFIG_LAST_HEARD
static last_heard_t qw_lh_e;	// the entry highlighted when the menu opened: later calls don't change what it acts on

// Talk here is a Quick Watch action (ADR 015 A5): outside it the menu only pins
static uint16_t qw_lh_row(uint16_t i)
{
	return ui_quickwatch_active() ? i : QW_LH_PIN;
}

static void qw_lh_open(void)
{
	qw_refresh();
	if (!ui_lh_entry(ui_lh_selected(), &qw_lh_e))
		qw_lh_e = (last_heard_t){ 0 };
}
#endif

static uint16_t qw_lh_count(void)
{
#if CONFIG_LAST_HEARD
	if (!ui_quickwatch_active())
		return 1u;
#endif
	return qw.count < QUICKWATCH_MAX ? QW_LH_N : 1u;
}

static void qw_lh_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
#if CONFIG_LAST_HEARD
	i = qw_lh_row(i);
#endif
	if (i == QW_LH_TALK)
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_TALK, "Talk here"));
	else {
		sbuf_t b;
		sb_init(&b, it->label, sizeof it->label);
		sb_str(&b, TR(QUICKWATCH_ROW_PIN_SLOT, "Pin to slot "));
		int free = quickwatch_lowest_free(&qw);
		sb_u32(&b, free >= 0 ? (uint32_t)free + 1u : 1u, 1);
	}
}

static void qw_lh_select(uint16_t i, bool hold)
{
	(void)hold;
#if CONFIG_LAST_HEARD
	uint16_t number = qw_lh_e.number;
	i = qw_lh_row(i);
#else
	const radio_view_t *v = ui_view();
	unsigned row = ui_scan_heard_row(v, ui_st.scan_sel);
	uint16_t number = v->scan_heard[row];
#endif
	if (i == QW_LH_TALK) {
		// A5: stay in Quick Watch and tune that channel, even when its slot was cleared
		qw_refresh();
		int slot = number != 0 ? quickwatch_find_channel(&qw, number) : -1;
#if CONFIG_LAST_HEARD
		// An entry that left the list since the menu opened has no channel to tune, so its talkgroup isn't set either
		bool talk = slot >= 0 || ui_lh_entry(qw_lh_e.serial, &qw_lh_e);
		if (slot >= 0)
			qw_set_marker((uint8_t)slot, false);
		else if (talk)
			radio_req_quickwatch_talk(qw_lh_e.serial);
#else
		if (slot >= 0)
			qw_set_marker((uint8_t)slot, false);
		else if (number != 0)
			radio_req_quickwatch_talk(number);
#endif
#if CONFIG_DMR && CONFIG_LAST_HEARD
		if (talk && qw_lh_e.mode == RADIO_MODE_DMR && qw_lh_e.dst != 0 && !(qw_lh_e.flags & LAST_HEARD_PRIVATE))
			(void)ui_svc_talk_to(qw_lh_e.dst, false, UI_TALK_TEMPORARY);
#elif CONFIG_DMR
		{
			radio_scan_heard_t e;
			if (ui_svc_scan_heard(row, &e) && e.mode == RADIO_MODE_DMR && e.tg != 0)
				(void)ui_svc_talk_to(e.tg, false, UI_TALK_TEMPORARY);
		}
#endif
		qw_lh_leave();
		while (ui_frame() != NULL && ui_frame()->scr != SCR_QUICKWATCH_LIVE &&
		       ui_frame()->scr != SCR_HOME)
			ui_pop();
		return;
	}
	channel_t ch;
	if (!codeplug_channel(number, &ch)) {
		ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
		return;
	}
	int dup = quickwatch_find_channel(&qw, number);
	if (dup >= 0) {
		qw_toast_already(dup);
		return;
	}
#if CONFIG_LAST_HEARD
	if (qw.count >= QUICKWATCH_MAX) {
		ui_toast(TR(QUICKWATCH_TOAST_FULL, "Slots full"));
		return;
	}
	uint16_t zone = qw_lh_e.zone, pos = qw_lh_e.pos;
#else
	// Resolve zone/pos for the channel
	uint16_t zone = 0, pos = 0;
	bool found = false;
	uint16_t nz = codeplug_zone_count();
	zone_t z;
	for (uint16_t zi = 0; zi < nz && !found; zi++) {
		if (!codeplug_zone(zi, &z))
			continue;
		for (uint16_t p = 0; p < z.count; p++) {
			if (z.channels[p] == number) {
				zone = zi;
				pos = p;
				found = true;
				break;
			}
		}
	}
#endif
	(void)qw_pin_channel(zone, pos, number);
	ui_pop();
	ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
}

const ui_scr_def_t ui_quickwatch_lh_screen = {
	.name = "quickwatch-lh", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(SCAN_LABEL_LAST_HEARD, "Last heard"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_lh_count, .item = qw_lh_item, .select = qw_lh_select,
#if CONFIG_LAST_HEARD
	.enter = qw_lh_open,
#endif
};
#endif

// Caller strip: five fixed positions (ADR 015 D6)
void ui_quickwatch_draw_pips(int x, int y, int max_w)
{
	qw_refresh();
	if (max_w < 8)
		return;
	const ui_layout_t *L = &ui_layout;
	int box_w = max_w / QUICKWATCH_MAX;
	if (box_w < 8)
		box_w = 8;
	int box_h = L->tiny->h + 4;
	if (gfx_height() >= UI_TALL_PX && box_h < 22)
		box_h = 22;
	uint8_t listen = qw.at < QUICKWATCH_MAX ? qw.at : 0;
	uint8_t ptt = qw_marker_slot();
	uint32_t now = hal_millis();
	color_t fade_recent = gfx_blend(ui_col.rx, ui_col.bg, 3, 5);
	color_t fade_older = gfx_blend(ui_col.rx, ui_col.bg, 4, 5);
	if (gfx_bpp() > 1) {
		color_t keep[4] = { ui_col.rx, fade_recent, fade_older, ui_col.fg };
		gfx_palette_keep(keep, 4);
	}
	// Active slot is wider: take space from neighbours
	int wide = box_w + box_w / 2;
	int narrow = (max_w - wide) / (QUICKWATCH_MAX - 1);
	if (narrow < 6)
		narrow = 6;
	int cx = x;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		bool here = i == listen;
		int bw = here ? wide : narrow;
		if (cx + bw > x + max_w)
			bw = x + max_w - cx;
		char dig[2] = { (char)('1' + i), 0 };
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		color_t fill = ui_col.hint_bg;
		color_t fg = ui_col.dim;
		if (qw.pin[i].kind == QUICKWATCH_EMPTY) {
			gfx_fill(cx, y, bw - 2, box_h, ui_col.hint_bg);
			gfx_rect(cx, y, bw - 2, box_h, ui_col.line);
			int tx = cx + (bw - 2 - L->tiny->w) / 2;
			int ty = y + (box_h - L->tiny->h) / 2;
			gfx_text(L->tiny, tx > cx ? tx : cx + 1, ty > y ? ty : y + 1, "-", ui_col.dim);
			cx += bw;
			continue;
		}
		if (here) {
			fill = ui_col.rx;
			fg = ui_col.pill_fg;
		} else if (qw.sig[i].live != 0) {
			fill = qw.sig[i].live_dim ? ui_col.dim :
			       (gfx_bpp() > 1 ? fade_recent : ui_col.line);
			fg = ui_col.fg;
		} else if (age == QW_FADE_RECENT) {
			fill = gfx_bpp() > 1 ? fade_recent : ui_col.line;
			fg = ui_col.fg;
		} else if (age == QW_FADE_OLDER) {
			fill = gfx_bpp() > 1 ? fade_older : ui_col.line;
			fg = ui_col.fg;
		}
		gfx_fill(cx, y, bw - 2, box_h, fill);
		gfx_rect(cx, y, bw - 2, box_h, ui_col.fg);
		if (here) {
			char name[16], nfit[16], line[24];
			qw_pin_name(&qw.pin[i], name, sizeof name);
			sbuf_t b;
			sb_init(&b, line, sizeof line);
			sb_chr(&b, dig[0]);
			sb_chr(&b, ' ');
			sb_str(&b, name);
			gfx_text_fit_end(L->tiny, line, bw - 4, nfit, sizeof nfit);
			gfx_text(L->tiny, cx + 2, y + (box_h - L->tiny->h) / 2, nfit, fg);
		} else {
			int tx = cx + (bw - 2 - L->tiny->w) / 2;
			int ty = y + (box_h - L->tiny->h) / 2;
			gfx_text(L->tiny, tx > cx ? tx : cx + 2, ty > y ? ty : y + 2, dig, fg);
		}
		if (i == ptt)
			gfx_hline(cx + 1, y + box_h - 1, bw - 4, ui_col.fg);
		cx += bw;
	}
}

static bool qw_resave;		// the slots stored may not be the radio's: written again once it takes changes

void ui_quickwatch_refused(void)
{
	qw_resave = true;
}

bool ui_quickwatch_tick(const radio_view_t *v)
{
	if (qw_resave && v->locked == RADIO_LOCK_NONE) {
		qw_resave = false;
		qw_refresh();
		qw_persist_local();
	}
	if (qw_resume && v->locked == RADIO_LOCK_NONE) {
		qw_resume = false;
		if (ui_svc_setting_get(UI_SET_QW_RESTING) != 0) {
			qw_refresh();
			if (qw.count != 0 && !v->hotspot && (v->vfo || v->zone_size != 0) &&
			    qw_start_scan()) {
				ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
				return true;
			}
			qw_set_resting(false);
		}
	}
	ui_frame_t *f = ui_frame();
	uint8_t scr = f != NULL ? f->scr : SCR_HOME;
#if CONFIG_SATELLITE_TLE
	if (qw_sat_return != 0 && v->locked == RADIO_LOCK_NONE && scr != SCR_SATELLITE && scr != SCR_SATELLITE_PASSES &&
	    scr != SCR_SATELLITE_TEXT && scr != SCR_VIEW)
		ui_quickwatch_leave_sat();
#endif
	if (!qw_session) {
		qw_ptt_gate(&qw_ptt_gated, false);
		return false;
	}
	if (v->scan != SCAN_QUICK && v->scan != SCAN_OFF && qw.count != 0) {
		qw_session = false;
		qw_set_resting(false);
		qw_ptt_gate(&qw_ptt_gated, false);
		return false;
	}
	bool holding = qw_on_call(v);
	bool freeze = scr == SCR_QUICKWATCH_MENU || scr == SCR_QUICKWATCH_ZONE ||
		      scr == SCR_QUICKWATCH_CH
#if QW_LH_FOCUS || CONFIG_LAST_HEARD
		      || scr == SCR_QUICKWATCH_LH
#endif
#if CONFIG_LAST_HEARD
		      || scr == SCR_LAST_HEARD
#elif QW_LH_FOCUS
		      || qw_lh_focus
#endif
		      ;
	if (freeze != qw_marker_frozen) {
		radio_req_quickwatch_freeze(freeze);
		qw_marker_frozen = freeze;
	}
	qw_refresh();
	qw_ptt_gate(&qw_ptt_gated, qw_ptt_blocked(scr));
	if (qw_was_holding && !holding)
		ui_app_request_wake();	// returning to the slot list after a call
	qw_was_holding = holding;
	if (!qw_live_rx(v)) {
#if GFX_MAX_ROWS > 64
		qw_was_live = false;
		qw_call_key = 0;
		qw_cycle_shown[0] = 0;
#endif
	}
#if GFX_MAX_ROWS > 64
	else if (holding && gfx_width() >= QW_BIG_MIN_W && scr == SCR_QUICKWATCH_LIVE) {
		uint32_t now = ui_st.now_ms != 0 ? ui_st.now_ms : hal_millis();
		const char *detail;
		qw_collect_call(v);
		qw_restart_cycle(v, now);
		detail = qw_cycle_text(now);
		if (strcmp(detail, qw_cycle_shown) != 0) {
			str_copy(qw_cycle_shown, sizeof qw_cycle_shown, detail);
			return true;
		}
	}
#endif
	if (v->scan == SCAN_OFF && qw.count != 0) {
		qw_session = false;
		qw_set_resting(false);
		qw_ptt_gate(&qw_ptt_gated, false);
	}
	return false;
}

void ui_quickwatch_remember_sat(void)
{
	qw_sat_return = ui_quickwatch_active() ? 2u : 1u;
}

void ui_quickwatch_enter_sat(void)
{
	ui_quickwatch_remember_sat();
	if (qw_session) {
		qw_stop_session();	// A5: choosing Satellite leaves the view and stops the scan
		ui_go_home();
	}
}

bool ui_quickwatch_ptt_ok(void)
{
	if (!qw_session)
		return true;
	qw_refresh();
	ui_frame_t *f = ui_frame();
	return !qw_ptt_blocked(f != NULL ? f->scr : SCR_HOME);
}

void ui_quickwatch_leave_sat(void)
{
	if (qw_sat_return == 0)
		return;
	uint8_t r = qw_sat_return;
	qw_sat_return = 0;
	if (r == 2u) {
		if (!ui_quickwatch_active())
			(void)qw_start_scan();
		return;
	}
	if (ui_quickwatch_active())
		qw_stop_session();
}

// --- View pick list (ADR 015 D1) ---

enum { VIEW_CHANNEL, VIEW_QUICKWATCH
#if CONFIG_SATELLITE_TLE
	, VIEW_SATELLITE
#endif
};

static uint16_t view_count(void)
{
#if CONFIG_SATELLITE_TLE
	return 3;
#else
	return 2;
#endif
}

static void view_item(uint16_t i, ui_item_t *it)
{
	item_num_set(it, (uint16_t)(i + 1u));
	if (i == VIEW_CHANNEL)
		str_copy(it->label, sizeof it->label, TR(VIEW_ROW_CHANNEL, "Channel"));
	else if (i == VIEW_QUICKWATCH)
		str_copy(it->label, sizeof it->label, TR(VIEW_ROW_QUICK_WATCH, "Quick Watch"));
#if CONFIG_SATELLITE_TLE
	else if (i == VIEW_SATELLITE)
		str_copy(it->label, sizeof it->label, TR(SATELLITE_2, "Satellite"));
#endif
}

static void view_select(uint16_t i, bool hold)
{
	(void)hold;
	if (i == VIEW_CHANNEL) {
		if (ui_quickwatch_active())
			qw_stop_session();
		ui_go_home();
		return;
	}
	if (i == VIEW_QUICKWATCH) {
		if (!ui_quickwatch_active()) {
			qw_go();
		} else {
			ui_pop();
		}
		return;
	}
#if CONFIG_SATELLITE_TLE
	if (i == VIEW_SATELLITE) {
		ui_quickwatch_enter_sat();
		if (ui_frame() != NULL && ui_frame()->scr == SCR_VIEW)
			ui_pop();
		ui_push(SCR_SATELLITE_PASSES, 0);
	}
#endif
}

const ui_scr_def_t ui_view_screen = {
	.name = "view", .flags = SF_LIST | SF_TUNES | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(VIEW_TITLE, "View"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = view_count, .item = view_item, .select = view_select,
};

#endif // CONFIG_QUICK_WATCH
