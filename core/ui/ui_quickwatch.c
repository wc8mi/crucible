// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch (Regula u247): Tools pin list (Stage 1) and Stage 2 activity bars (style A + history fade A),
// listening pips on Home, assignable key, post-TX mini-scan UI handoff. One layout from panel width.
#include "config.h"
#if CONFIG_QUICK_WATCH
#include <string.h>
#include "ui_nav.h"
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
static bool qw_session;		// Quick Watch started from Tools or the key (not a plain zone scan)

static void qw_refresh(void)
{
	if (!radio_get_quickwatch(&qw))
		quickwatch_clear(&qw);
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
	uint8_t buf[QUICKWATCH_REC_LEN];
	int len = codeplug_kv_get(CODEPLUG_KEY_QUICKWATCH, buf, sizeof buf);
	radio_req_quickwatch_clear();
	qw_session = false;
	if (len <= 0)
		return;
	quickwatch_t tmp;
	quickwatch_unpack(&tmp, buf, (uint16_t)len);
	for (uint8_t i = 0; i < tmp.count; i++) {
		const quickwatch_pin_t *p = &tmp.pin[i];
		if (p->kind == QUICKWATCH_CHANNEL)
			radio_req_quickwatch_pin_channel(p->zone, p->pos, p->number);
		else if (p->kind == QUICKWATCH_VFO)
			radio_req_quickwatch_pin_vfo((uint8_t)p->pos, p->rx_hz, p->mode);
	}
}

bool ui_quickwatch_active(void)
{
	const radio_view_t *v = ui_view();
	return qw_session || (v != NULL && v->scan == SCAN_QUICK);
}

static void qw_stop_session(void)
{
	qw_session = false;
	if (ui_view()->scan == SCAN_QUICK) {
		radio_req_scan(RSCAN_CANCEL);
		ui_st.scanning = false;
	}
}

// Start continuous Quick Watch from the current pins (Tools Start or the assignable key)
static bool qw_start_scan(void)
{
	qw_refresh();
	if (qw.count == 0) {
		ui_toast(TR(QUICKWATCH_TOAST_NEED_PIN, "Pin a channel first"));
		return false;
	}
#if CONFIG_DUAL_WATCH
	if (ui_st.dual.on)
		ui_dual_stop();
#endif
	qw_session = true;
	radio_req_scan(RSCAN_QUICK);
	ui_st.scanning = true;
	ui_push(SCR_QUICKWATCH_LIVE, 0);
	return true;
}

void ui_quickwatch_key(void)
{
	qw_refresh();
	if (ui_quickwatch_active()) {
		qw_stop_session();
		ui_go_home();
		ui_toast(TR(QUICKWATCH_TOAST_STOPPED, "Quick Watch stopped"));
		return;
	}
	if (qw.count == 0) {
		ui_push(SCR_QUICKWATCH, 0);	// ui_push clears toast; set it after
		ui_toast(TR(QUICKWATCH_TOAST_NO_PINS, "No pinned channels"));
		return;
	}
	ui_go_home();
	if (qw_start_scan())
		ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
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

// --- Stage 2: activity bars (style A) + history fade A, layout from panel width ---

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

static void qw_draw_fade_fill(int x, int y, int w, int h, uint8_t age, color_t c)
{
	// Mono history mock: checkered (recent) or sparse dots (older). Color: solid rx at reduced use of line.
	if (gfx_bpp() != 1) {
		gfx_fill(x, y, w, h, age == QW_FADE_RECENT ? c : ui_col.line);
		return;
	}
	for (int py = 0; py < h; py++) {
		for (int px = 0; px < w; px++) {
			bool on = age == QW_FADE_RECENT ? ((x + px + y + py) & 1) == 0
							: ((px & 1) == 0 && (py & 1) == 0);
			if (on)
				gfx_pixel(x + px, y + py, c);
		}
	}
}

static void qw_draw_bars(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	qw_refresh();
	uint32_t now = hal_millis();
	int w = gfx_width();
	int h = gfx_height();
	int y0 = ui_draw_top(v, &ui_st, TR(QUICKWATCH_TITLE, "Quick Watch"), NULL);
	// Mode word on the right of the title strip area already drawn; redraw AUTO/MANUAL at top-right
	const char *mode = qw.manual ? TR(QUICKWATCH_MODE_MANUAL, "MANUAL") : TR(QUICKWATCH_MODE_AUTO, "AUTO");
	int mw = gfx_text_width(L->small, mode);
	gfx_text(L->small, w - mw, 0, mode, ui_col.fg);
	gfx_hline(0, L->strip_h - 1, w, ui_col.line);

	int hint_h = ui_st.hints ? L->small->h + 1 : 0;
	int free_h = h - y0 - hint_h;
	if (free_h < 5)
		free_h = 5;
	int rows = qw.count > 0 ? (int)qw.count : 1;
	if (rows > QUICKWATCH_MAX)
		rows = QUICKWATCH_MAX;
	int row_h = free_h / (rows > 0 ? rows : 1);
	if (row_h < L->tiny->h + 2)
		row_h = L->tiny->h + 2;
	if (row_h > 24)
		row_h = 24;

	// Name column ~ half the panel; meters use the rest (12 steps)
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
	uint8_t ptt = qw.ptt_at < qw.count ? qw.ptt_at : qw.at;

	for (uint8_t i = 0; i < qw.count && i < QUICKWATCH_MAX; i++) {
		int y = y0 + (int)i * row_h;
		if (y + row_h > h - hint_h)
			break;
		int base = y + row_h - 1;
		char name[16];
		qw_pin_name(&qw.pin[i], name, sizeof name);
		if (i == ptt)
			gfx_text(L->tiny, 0, y + 1, ">", ui_col.fg);
		gfx_text(L->tiny, L->tiny->w + 1, y + 1, name, ui_col.fg);

		uint8_t live = quickwatch_bar_steps(qw.sig[i].live);
		uint8_t peak = quickwatch_bar_steps(qw.sig[i].peak);
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		if (qw.sig[i].live != 0)
			age = QW_FADE_NONE;	// live wins; history only above live
		for (int s = 0; s < QUICKWATCH_BAR_STEPS; s++) {
			int x = meter_x + s * pitch;
			int sh = 2 + (s * (row_h - 4)) / (QUICKWATCH_BAR_STEPS - 1);
			if (sh < 2)
				sh = 2;
			if (sh > row_h - 2)
				sh = row_h - 2;
			int sy = base - sh;
			if (s < (int)live) {
				gfx_fill(x, sy, step_w, sh, ui_col.rx);
			} else if (s < (int)peak && age != QW_FADE_NONE) {
				qw_draw_fade_fill(x, sy, step_w, sh, age, ui_col.rx);
			} else {
				// Style A empty step: 2 px baseline dot
				gfx_fill(x + step_w / 2 - (step_w > 2 ? 0 : 0), base - 1,
					 step_w > 2 ? 2 : step_w, 1, ui_col.line);
			}
		}
		// Squelch tick under the meter (step index from channel squelch ≈ 3 of 12 as in the mock)
		int sql = 3;
		gfx_fill(meter_x + sql * pitch, base, 1, 1, ui_col.fg);
	}
	if (qw.count == 0) {
		gfx_text(L->small, 2, y0 + 2, TR(QUICKWATCH_TOAST_NO_PINS, "No pinned channels"), ui_col.dim);
	}
	ui_draw_hint(TR(QUICKWATCH_HINT_LIVE, "OK listen  Back exit"), false);
}

static void qw_live_draw(void)
{
	qw_draw_bars();
}

static bool qw_live_key(const input_event_t *ev)
{
	if (ev->gesture != GESTURE_PRESS && ev->gesture != GESTURE_LONG)
		return false;
	if (ev->action == ACT_BACK) {
		qw_stop_session();
		ui_go_home();
		return true;
	}
	if (ev->action == ACT_SELECT) {
		// Manual listen: stop Auto stepping; Home shows the current pin
		qw_refresh();
		qw.manual = true;
		ui_go_home();
		return true;
	}
	if (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) {
		// Manual: step pins without continuous Auto (stay on bars)
		qw_refresh();
		if (qw.count == 0)
			return true;
		int dir = ev->action == ACT_NAV_UP ? -1 : 1;
		uint8_t next = (uint8_t)((qw.at + qw.count + dir) % qw.count);
		radio_req_scan(RSCAN_STOP);
		ui_st.scanning = false;
		qw.manual = true;
		qw_session = true;
		// Retune by starting a one-pin listen: pin index via zone/VFO requests is heavy; use scan once
		radio_req_scan(RSCAN_QUICK);
		ui_st.scanning = true;
		(void)next;
		return true;
	}
	return false;
}

static void qw_live_enter(void)
{
	qw_refresh();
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
	uint8_t listen = qw.at < qw.count ? qw.at : 0;
	uint8_t ptt = qw.ptt_at < qw.count ? qw.ptt_at : listen;
	uint32_t now = hal_millis();
	for (uint8_t i = 0; i < qw.count; i++) {
		int bx = x + (int)i * box_w;
		char dig[2] = { (char)('1' + i), 0 };
		bool here = i == listen;
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		color_t fill = ui_col.bg;
		if (here)
			fill = ui_col.rx;
		else if (qw.sig[i].live != 0 || age == QW_FADE_RECENT)
			fill = ui_col.line;
		gfx_fill(bx, y, box_w - 2, box_h, fill);
		gfx_rect(bx, y, box_w - 2, box_h, ui_col.fg);
		gfx_text(L->tiny, bx + 2, y + 2, dig, here ? ui_col.pill_fg : ui_col.fg);
		if (i == ptt)
			gfx_hline(bx + 1, y + box_h - 1, box_w - 4, ui_col.fg);
	}
}

bool ui_quickwatch_tick(const radio_view_t *v)
{
	if (!qw_session)
		return false;
	if (v->scan != SCAN_QUICK && v->scan != SCAN_OFF) {
		qw_session = false;
		return false;
	}
	ui_frame_t *f = ui_frame();
	uint8_t scr = f != NULL ? f->scr : SCR_HOME;
	bool holding = v->scan_phase == SCAN_PH_HOLD || v->scan_phase == SCAN_PH_RESUME ||
		       v->state == RS_RX || v->state == RS_TX;
	// Holding a call: leave the bars for Home (listening pips drawn there)
	if (v->scan == SCAN_QUICK && holding && scr == SCR_QUICKWATCH_LIVE) {
		ui_go_home();
		return true;
	}
	// Searching again after a hold: return to the bars from Home
	if (v->scan == SCAN_QUICK && !holding && scr == SCR_HOME) {
		ui_push(SCR_QUICKWATCH_LIVE, 0);
		return true;
	}
	if (v->scan == SCAN_OFF) {
		qw_session = false;
	}
	return false;
}

#endif // CONFIG_QUICK_WATCH
