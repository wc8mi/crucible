// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch views (ADR 015): five fixed favorite slots, Channel ↔ Quick Watch resting views,
// Pin to Quick Watch key, style A bars with interference dimming, Last heard on tall and 128x64 pages.
#include "config.h"
#if CONFIG_QUICK_WATCH
#include <string.h>
#include "ui_nav.h"
#include "ui_app.h"
#include "ui_svc.h"
#include "ui_screens.h"
#include "fmt.h"
#include "i18n.h"
#include "gfx.h"
#include "hal_time.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "radio/radio.h"
#include "radio/scan.h"
#include "radio/quickwatch.h"

enum { QW_START, QW_PIN, QW_CLEAR, QW_PINS };

static quickwatch_t qw;
static bool qw_session;		// Quick Watch is the current resting view (scan session)
static bool qw_resume;		// power on: restore Quick Watch if SETTINGS_QW_ON and a slot is filled
static bool qw_lh_page;		// 128x64: Last heard is a second page below the slots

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

void ui_quickwatch_boot(void)
{
	qw_session = false;
	qw_resume = true;	// try once after the radio is on a channel (Channel fallback if empty)
	qw_lh_page = false;
	radio_req_quickwatch_load();	// radio task unpacks sparse CODEPLUG_KEY_QUICKWATCH
}

bool ui_quickwatch_active(void)
{
	const radio_view_t *v = ui_view();
	return qw_session || (v != NULL && v->scan == SCAN_QUICK);
}

static void qw_stop_session(void)
{
	qw_session = false;
	qw_set_resting(false);	// Channel is the fallback resting view
	qw_lh_page = false;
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
	qw_lh_page = false;
	if (qw.count != 0) {
		radio_req_scan(RSCAN_QUICK);
		ui_st.scanning = true;
	}
	ui_push(SCR_QUICKWATCH_LIVE, 0);
	return true;
}

void ui_quickwatch_key(void)
{
	qw_refresh();
	if (ui_quickwatch_active()) {
		qw_stop_session();
		ui_go_home();
		return;
	}
	ui_go_home();
	(void)qw_start_scan();
	if (qw.count != 0)
		ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
}

// Pin to Quick Watch key (ADR 015 D4): pin or unpin the Channel-view channel; toast only
void ui_quickwatch_pin_key(void)
{
	const radio_view_t *v = ui_view();
	qw_refresh();
	if (ui_quickwatch_active()) {
		ui_toast(TR(QUICKWATCH_TOAST_PIN_CHANNEL, "Pin from Channel view"));
		return;
	}
	if (v->vfo) {
		int at = quickwatch_find_vfo(&qw, v->ch.rx_hz);
		if (at >= 0) {
			radio_req_quickwatch_unpin_vfo(v->ch.rx_hz);
			(void)quickwatch_unpin_vfo(&qw, v->ch.rx_hz);
			qw_persist_local();
			ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
			return;
		}
		if (v->ch.rx_hz == 0) {
			ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
			return;
		}
		if (qw.count >= QUICKWATCH_MAX) {
			ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
			return;
		}
		radio_req_quickwatch_pin_vfo(v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
		(void)quickwatch_pin_vfo(&qw, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
		return;
	}
	if (v->channel_number == 0) {
		ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
		return;
	}
	int at = quickwatch_find_channel(&qw, v->channel_number);
	if (at >= 0) {
		radio_req_quickwatch_unpin_channel(v->channel_number);
		(void)quickwatch_unpin_channel(&qw, v->channel_number);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
		return;
	}
	if (qw.count >= QUICKWATCH_MAX) {
		ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
		return;
	}
	radio_req_quickwatch_pin_channel(v->zone_index, v->zone_pos, v->channel_number);
	int slot = quickwatch_pin_channel(&qw, v->zone_index, v->zone_pos, v->channel_number);
	qw_persist_local();
	if (slot >= 0)
		ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
}

void ui_quickwatch_view_key(void)
{
	ui_push(SCR_VIEW, 0);
}

static uint16_t qw_count(void)
{
	qw_refresh();
	return (uint16_t)(QW_PINS + qw.count);
}

static void qw_item(uint16_t i, ui_item_t *it)
{
	qw_refresh();
	item_num_set(it, (uint16_t)(i + 1u));
	if (i == QW_START) {
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_START, "Start Quick Watch"));
		if (qw.count == 0)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	if (i == QW_PIN) {
		const radio_view_t *v = ui_view();
		bool pinned = v->vfo ? quickwatch_find_vfo(&qw, v->ch.rx_hz) >= 0
				     : quickwatch_find_channel(&qw, v->channel_number) >= 0;
		str_copy(it->label, sizeof it->label,
			 pinned ? TR(QUICKWATCH_ROW_UNPIN_HERE, "Unpin this channel")
				: TR(QUICKWATCH_ROW_PIN_HERE, "Pin this channel"));
		if (!pinned && qw.count >= QUICKWATCH_MAX)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	if (i == QW_CLEAR) {
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_CLEAR, "Clear all pins"));
		if (qw.count == 0)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	uint8_t pi = (uint8_t)(i - QW_PINS);
	const quickwatch_pin_t *p = &qw.pin[pi];
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	if (p->kind == QUICKWATCH_VFO) {
		sb_str(&b, tr(TRX(QUICKWATCH_LABEL_VFO, "VFO")));
		sb_chr(&b, ' ');
		sb_freq(&b, p->rx_hz);
	} else {
		char name[CODEPLUG_NAME_LEN + 1];
		if (codeplug_channel_name(p->number, name))
			sb_str(&b, name);
		else {
			sb_chr(&b, '#');
			sb_u32(&b, p->number, 1);
		}
	}
	str_copy(it->value, sizeof it->value, TR(QUICKWATCH_VALUE_UNPIN, "Unpin"));
}

static void qw_select(uint16_t i, bool hold)
{
	(void)hold;
	qw_refresh();
	const radio_view_t *v = ui_view();
	if (i == QW_START) {
		if (!qw_start_scan())
			return;
		ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
		return;
	}
	if (i == QW_PIN) {
		if (v->vfo) {
			if (quickwatch_find_vfo(&qw, v->ch.rx_hz) >= 0) {
				radio_req_quickwatch_unpin_vfo(v->ch.rx_hz);
				(void)quickwatch_unpin_vfo(&qw, v->ch.rx_hz);
				ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
			} else if (qw.count >= QUICKWATCH_MAX) {
				ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
				return;
			} else {
				radio_req_quickwatch_pin_vfo(v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
				(void)quickwatch_pin_vfo(&qw, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
				ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
			}
		} else if (v->channel_number == 0) {
			ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
			return;
		} else if (quickwatch_find_channel(&qw, v->channel_number) >= 0) {
			radio_req_quickwatch_unpin_channel(v->channel_number);
			(void)quickwatch_unpin_channel(&qw, v->channel_number);
			ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
		} else if (qw.count >= QUICKWATCH_MAX) {
			ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
			return;
		} else {
			radio_req_quickwatch_pin_channel(v->zone_index, v->zone_pos, v->channel_number);
			(void)quickwatch_pin_channel(&qw, v->zone_index, v->zone_pos, v->channel_number);
			ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
		}
		qw_persist_local();
		return;
	}
	if (i == QW_CLEAR) {
		radio_req_quickwatch_clear();
		quickwatch_clear(&qw);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_CLEARED, "Pins cleared"));
		return;
	}
	uint8_t pi = (uint8_t)(i - QW_PINS);
	if (pi < qw.count) {
		radio_req_quickwatch_unpin_at(pi);
		(void)quickwatch_unpin_at(&qw, pi);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
	}
}

static void qw_enter(void)
{
	ui_quickwatch_boot();
	qw_refresh();
}

const ui_scr_def_t ui_quickwatch_screen = {
	.name = "quickwatch", .flags = SF_LIST | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(QUICKWATCH_TITLE, "Quick Watch"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_count, .item = qw_item, .select = qw_select, .enter = qw_enter,
};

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
	radio_req_quickwatch_pin_channel(zone, pos, number);
	(void)quickwatch_pin_channel(&qw, zone, pos, number);
	qw_persist_local();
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

enum { QW_LH_NONE, QW_LH_LINE, QW_LH_LIST };

typedef struct {
	int y0;
	int hint_h;
	int free_h;
	int row_h;
	int bars_h;
	int ptt_h;
	int rows;
	int lh;		// QW_LH_*
} qw_layout_t;

// Last layout from draw (or a matching y0 compute); keys share this so OK/Up/Down agree with what is drawn
static qw_layout_t qw_lay;
static bool qw_lay_ok;

// Content top under the status strip: same formula as ui_draw_top's titled path without drawing
static int qw_content_y0(void)
{
	return ui_layout.strip_h +
	       (gfx_height() >= UI_TALL_PX ? ui_layout.small->h + 2 : 0);
}

static void qw_pin_name(const quickwatch_pin_t *p, char *out, size_t cap)
{
	sbuf_t b;
	sb_init(&b, out, cap);
	if (p->kind == QUICKWATCH_VFO) {
		sb_freq(&b, p->rx_hz);
		return;
	}
	char name[CODEPLUG_NAME_LEN + 1];
	if (codeplug_channel_name(p->number, name)) {
		// Style A: names ≤9 characters
		size_t n = 0;
		while (name[n] != 0 && n < 9 && n + 1 < cap)
			n++;
		memcpy(out, name, n);
		out[n] = 0;
		return;
	}
	sb_chr(&b, '#');
	sb_u32(&b, p->number, 1);
}

static uint8_t qw_pin_mode(const quickwatch_pin_t *p)
{
	if (p->kind == QUICKWATCH_VFO)
		return p->mode;
	channel_t ch;
	if (codeplug_channel(p->number, &ch))
		return ch.mode;
	return RADIO_MODE_FM;
}

static void qw_draw_fade_mono(int x, int y, int w, int h, uint8_t age, color_t c)
{
	// Mono history fade A: dither rx so history reads without a second solid fill.
	for (int py = 0; py < h; py++) {
		for (int px = 0; px < w; px++) {
			bool on = age == QW_FADE_RECENT ? ((x + px + y + py) & 1) == 0
							: ((px & 1) == 0 && (py & 1) == 0);
			if (on)
				gfx_pixel(x + px, y + py, c);
		}
	}
}

// Panel-height classes: tall list, 160x128 one Heard line, tighter omit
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
	if (out->rows > QUICKWATCH_MAX)
		out->rows = QUICKWATCH_MAX;
	out->row_h = L->tiny->h + 5;
	if (out->row_h < 11)
		out->row_h = 11;
	if (out->row_h > 24)
		out->row_h = 24;
	out->bars_h = out->rows * out->row_h;
	out->ptt_h = L->small->h + 2;
	// Last-heard by panel class (not hint-dependent): tall list, 160x128 one line, tighter omit
	if (h >= 200)
		out->lh = QW_LH_LIST;
	else if (h >= 128)
		out->lh = QW_LH_LINE;
	else
		out->lh = QW_LH_LIST;	// 128x64: Last heard as a second page (ADR 015 D3)
	int reserve = out->ptt_h;
	if (out->lh == QW_LH_LINE)
		reserve += L->tiny->h + 1;
	else if (out->lh == QW_LH_LIST)
		reserve += L->small->h + 2 + 3 * (2 * L->small->h);	// title + a few two-line rows; rest fills
	if (out->free_h - reserve > out->bars_h) {
		int grow = (out->free_h - reserve) / (out->rows > 0 ? out->rows : 1);
		if (grow > 24)
			grow = 24;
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

// Caller / TG-or-mode / "-" for a store entry (signal-only pins never decoded stay "-")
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

static void qw_draw_heard_line(int y, uint32_t now)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	radio_scan_heard_t e;
	if (ui_scan_heard_count(v) == 0 || !ui_svc_scan_heard(0, &e))
		return;
	char who[24], tg[16], age[12], line[48];
	qw_heard_who(&e, who, sizeof who);
	qw_heard_tg_or_mode(&e, tg, sizeof tg);
	sbuf_t ab;
	sb_init(&ab, age, sizeof age);
	if (e.noted_ms != 0 && now >= e.noted_ms)
		sb_age_short(&ab, now - e.noted_ms);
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

static void qw_draw_heard_list(int y, int bottom, uint32_t now)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	int w = gfx_width();
	const font_t *f = L->small;
	gfx_hline(0, y, w, ui_col.line);
	y += 2;
	gfx_text(L->tiny, 0, y, TR(SCAN_LABEL_LAST_HEARD, "Last heard"), ui_col.dim);
	y += L->tiny->h + 2;
	unsigned n = ui_scan_heard_count(v);
	unsigned sel = ui_scan_heard_row(v, ui_st.scan_sel);
	int rh = 2 * f->h;	// channel on the first line; caller / TG / age on the second (as zone-scan Last heard)
	static radio_scan_heard_t e;
	for (unsigned i = 0; i < n && y + rh <= bottom; i++, y += rh) {
		if (!ui_svc_scan_heard(i, &e))
			break;
		bool focus = i == sel;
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
}

static void qw_draw_bars(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	qw_refresh();
	uint32_t now = ui_st.now_ms != 0 ? ui_st.now_ms : hal_millis();
	int w = gfx_width();
	int h = gfx_height();
	// Custom draw: clear so the pin list underneath does not show through (gallery / layout check)
	gfx_clear(ui_col.bg);
	int y0 = ui_draw_top(v, &ui_st, TR(QUICKWATCH_TITLE, "Quick Watch"), NULL);
	const char *mode_pill = qw.held ? TR(QUICKWATCH_MODE_HOLD, "HOLD") : TR(QUICKWATCH_MODE_AUTO, "AUTO");
	int ph = L->small->h;
	int pw = gfx_text_width(L->small, mode_pill) + 4;
	color_t apfg = qw.held ? ui_col.fg : ui_col.idle_fg;
	color_t apbg = qw.held ? ui_col.warn : ui_col.idle;
	if (apfg == apbg)
		apfg = ui_col.pill_dark_fg;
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
	uint8_t ptt = (qw.ptt_at < QUICKWATCH_MAX && qw.pin[qw.ptt_at].kind != QUICKWATCH_EMPTY)
			      ? qw.ptt_at : (qw.at < QUICKWATCH_MAX ? qw.at : 0);
	int name_x = L->tiny->w + 1;
	int row = 0;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw.pin[i].kind == QUICKWATCH_EMPTY)
			continue;
		int y = lay->y0 + row * lay->row_h;
		row++;
		if (y + lay->row_h > lay->y0 + lay->bars_h)
			break;
		int base = y + lay->row_h - 2;
		char name[16], nfit[16], num[4];
		const char *mode = ui_mode_name(qw_pin_mode(&qw.pin[i]));
		qw_pin_name(&qw.pin[i], name, sizeof name);
		num[0] = (char)('1' + i);
		num[1] = 0;
		int mode_w = gfx_text_width(L->tiny, mode);
		int mode_x = meter_x - mode_w - 2;
		int name_max = mode_x - name_x - 2;
		if (name_max < 3 * L->tiny->w)
			name_max = 3 * L->tiny->w;
		if (i == ptt)
			gfx_text(L->tiny, 0, y + 1, ">", ui_col.fg);
		else
			gfx_text(L->tiny, 0, y + 1, num, ui_col.dim);
		gfx_text_fit_end(L->tiny, name, name_max, nfit, sizeof nfit);
		gfx_text(L->tiny, name_x, y + 1, nfit, ui_col.fg);
		if (mode_x >= name_x + gfx_text_width(L->tiny, nfit) + 2)
			gfx_text(L->tiny, mode_x, y + 1, mode, ui_col.dim);

		uint8_t live = quickwatch_bar_steps(qw.sig[i].live);
		uint8_t peak = quickwatch_bar_steps(qw.sig[i].peak);
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		bool dim_live = qw.sig[i].live_dim != 0;
		if (qw.sig[i].live != 0)
			age = QW_FADE_NONE;
		for (int s = 0; s < QUICKWATCH_BAR_STEPS; s++) {
			int x = meter_x + s * pitch;
			int sh = 2 + (s * (lay->row_h - 4)) / (QUICKWATCH_BAR_STEPS - 1);
			if (sh < 2)
				sh = 2;
			if (sh > lay->row_h - 2)
				sh = lay->row_h - 2;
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
				int dx = step_w > 2 ? (step_w - 2) / 2 : 0;
				gfx_fill(x + dx, base - 1, step_w > 2 ? 2 : step_w, 1, ui_col.line);
			}
		}
		int sql = (int)v->squelch * (QUICKWATCH_BAR_STEPS - 1) / 9;
		if (sql < 0)
			sql = 0;
		if (sql >= QUICKWATCH_BAR_STEPS)
			sql = QUICKWATCH_BAR_STEPS - 1;
		gfx_fill(meter_x + sql * pitch, base, step_w > 1 ? step_w : 1, 1, ui_col.fg);
	}
	if (qw.count == 0) {
		gfx_text(L->small, 2, lay->y0 + 2, TR(QUICKWATCH_ROW_ADD, "Add channel..."), ui_col.dim);
	}

	int y_ptt = lay->y0 + lay->bars_h + 1;
	if (y_ptt + lay->ptt_h <= h - lay->hint_h)
		qw_draw_ptt_line(y_ptt, ptt);

	int y_lh = y_ptt + lay->ptt_h;
	if (lay->lh == QW_LH_LINE && y_lh + L->tiny->h <= h - lay->hint_h)
		qw_draw_heard_line(y_lh, now);
	else if (lay->lh == QW_LH_LIST && ui_scan_heard_count(v) != 0 && y_lh < h - lay->hint_h)
		qw_draw_heard_list(y_lh, h - lay->hint_h, now);

	const char *hint = lay->lh == QW_LH_LIST && ui_scan_heard_count(v) != 0 ?
			   TR(SCAN_HINT_OK_GO, "OK Go  Back stop") :
			   TR(QUICKWATCH_HINT_LIVE, "OK listen  Back exit");
	ui_draw_hint(hint, false);
}

static void qw_live_draw(void)
{
	qw_draw_bars();
}

static bool qw_list_shown(void)
{
	qw_refresh();
	if (!qw_lay_ok) {
		qw_layout(&qw_lay, qw_content_y0());
		qw_lay_ok = true;
	}
	return qw_lay.lh == QW_LH_LIST && ui_scan_heard_count(ui_view()) != 0;
}

static bool qw_live_key(const input_event_t *ev)
{
	if (ev->gesture != GESTURE_PRESS && ev->gesture != GESTURE_LONG)
		return false;
	if (ev->action == ACT_BACK) {
		return true;	// ADR 015 D1: Back in Quick Watch does nothing
	}
	// List nav is press only so Hold Up/Down can still stop Quick Watch (spec 2.2a)
	if (ev->gesture == GESTURE_PRESS && qw_list_shown() &&
	    (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN)) {
		const radio_view_t *v = ui_view();
		unsigned n = ui_scan_heard_count(v);
		unsigned row = ui_scan_heard_row(v, ui_st.scan_sel);
		if (ev->action == ACT_NAV_UP)
			row = row > 0 ? row - 1u : n - 1u;
		else
			row = row + 1u < n ? row + 1u : 0u;
		ui_st.scan_sel = v->scan_heard[row];
		return true;
	}
	if (ev->gesture == GESTURE_PRESS && ev->action == ACT_SELECT) {
		if (qw_list_shown()) {
			const radio_view_t *v = ui_view();
			unsigned row = ui_scan_heard_row(v, ui_st.scan_sel);
			uint16_t number = v->scan_heard[row];
			qw_session = false;
			ui_svc_scan_last_heard(number);
			ui_go_home();
			return true;
		}
		// Short / no list: leave the bars for Home while Quick Watch keeps scanning
		ui_go_home();
		return true;
	}
	if ((ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) &&
	    ui_st.hold_updown == UI_HOLD_UPDOWN_QUICK_WATCH) {
		qw_stop_session();
		ui_go_home();
		ui_toast(TR(QUICKWATCH_TOAST_STOPPED, "Quick Watch stopped"));
		return true;
	}
	return false;
}

static void qw_live_enter(void)
{
	qw_refresh();
	ui_st.scan_sel = 0;	// newest entry selected in the T2 list
}

const ui_scr_def_t ui_quickwatch_live_screen = {
	.name = "quickwatch-live", .flags = SF_FIELD,
	.draw = qw_live_draw, .key = qw_live_key, .enter = qw_live_enter,
};

// Listening pips on Home while Quick Watch holds a pin
void ui_quickwatch_draw_pips(int x, int y, int max_w)
{
	qw_refresh();
	if (qw.count == 0 || max_w < 8)
		return;
	const ui_layout_t *L = &ui_layout;
	int box_w = max_w / (int)qw.count;
	if (box_w < 8)
		box_w = 8;
	if (box_w > 40)
		box_w = 40;
	int box_h = L->tiny->h + 4;
	if (gfx_height() >= UI_TALL_PX && box_h < 22)
		box_h = 22;
	uint8_t listen = qw.at < QUICKWATCH_MAX ? qw.at : 0;
	uint8_t ptt = (qw.ptt_at < QUICKWATCH_MAX && qw.pin[qw.ptt_at].kind != QUICKWATCH_EMPTY)
			      ? qw.ptt_at : listen;
	uint32_t now = hal_millis();
	color_t fade_recent = gfx_blend(ui_col.rx, ui_col.bg, 3, 5);
	color_t fade_older = gfx_blend(ui_col.rx, ui_col.bg, 4, 5);
	if (gfx_bpp() > 1) {
		color_t keep[4] = { ui_col.rx, fade_recent, fade_older, ui_col.fg };
		gfx_palette_keep(keep, 4);
	}
	int drawn = 0;
	for (uint8_t i = 0; i < QUICKWATCH_MAX; i++) {
		if (qw.pin[i].kind == QUICKWATCH_EMPTY)
			continue;
		int bx = x + drawn * box_w;
		drawn++;
		char dig[2] = { (char)('1' + i), 0 };
		bool here = i == listen;
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		color_t fill = ui_col.hint_bg;
		color_t fg = ui_col.dim;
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
		gfx_fill(bx, y, box_w - 2, box_h, fill);
		gfx_rect(bx, y, box_w - 2, box_h, ui_col.fg);
		int tx = bx + (box_w - 2 - L->tiny->w) / 2;
		int ty = y + (box_h - L->tiny->h) / 2;
		gfx_text(L->tiny, tx > bx ? tx : bx + 2, ty > y ? ty : y + 2, dig, fg);
		if (i == ptt)
			gfx_hline(bx + 1, y + box_h - 1, box_w - 4, ui_col.fg);
	}
}

bool ui_quickwatch_tick(const radio_view_t *v)
{
	if (qw_resume) {
		qw_resume = false;
		if (ui_svc_setting_get(UI_SET_QW_RESTING) != 0) {
			qw_refresh();
			if (qw.count != 0 && !v->hotspot && (v->vfo || v->zone_size != 0) &&
			    qw_start_scan()) {
				ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
				return true;
			}
			qw_set_resting(false);	// empty pins → Channel fallback
		}
	}
	if (!qw_session)
		return false;
	if (v->scan != SCAN_QUICK && v->scan != SCAN_OFF && qw.count != 0) {
		qw_session = false;
		qw_set_resting(false);
		return false;
	}
	ui_frame_t *f = ui_frame();
	uint8_t scr = f != NULL ? f->scr : SCR_HOME;
	bool holding = v->scan_phase == SCAN_PH_HOLD || v->scan_phase == SCAN_PH_RESUME ||
		       v->state == RS_RX || v->state == RS_TX;
	if (v->scan == SCAN_QUICK && holding && scr == SCR_QUICKWATCH_LIVE) {
		ui_go_home();
		return true;
	}
	if (v->scan == SCAN_QUICK && !holding && scr == SCR_HOME) {
		ui_push(SCR_QUICKWATCH_LIVE, 0);
		ui_app_request_wake();	// ADR 015 D8: wake when returning to the slot list
		return true;
	}
	if (v->scan == SCAN_OFF && qw.count != 0) {
		qw_session = false;
		qw_set_resting(false);
	}
	return false;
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
			ui_go_home();
			(void)qw_start_scan();
		} else {
			ui_pop();	// already there: leave the pick list
		}
		return;
	}
#if CONFIG_SATELLITE_TLE
	if (i == VIEW_SATELLITE) {
		ui_pop();
		ui_push(SCR_SATELLITE_PASSES, 0);
	}
#endif
}

const ui_scr_def_t ui_view_screen = {
	.name = "view", .flags = SF_LIST | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(VIEW_TITLE, "View"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = view_count, .item = view_item, .select = view_select,
};

#endif // CONFIG_QUICK_WATCH
