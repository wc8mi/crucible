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
	ui_quickwatch_heard_clear();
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
// Color (bpp > 1): history is solid blends of theme `rx` toward `bg` (two shades). Mono: checkered then sparse.
// Tall panels (UI_TALL_PX): T2 Last heard list under the bars. Store fill waits on u184 (#547); stub hook below.

// Blend of two theme colors (num/den toward `toward`). Named ui_col sources only — no hard-coded RGB.
static color_t qw_theme_blend(color_t from, color_t toward, unsigned num, unsigned den)
{
	if (den == 0)
		den = 1;
	if (num > den)
		num = den;
	unsigned r = ((from >> 11) * (den - num) + (toward >> 11) * num) / den;
	unsigned g = (((from >> 5) & 0x3Fu) * (den - num) + ((toward >> 5) & 0x3Fu) * num) / den;
	unsigned b = ((from & 0x1Fu) * (den - num) + (toward & 0x1Fu) * num) / den;
	return (color_t)((r << 11) | (g << 5) | b);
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

// --- T2 Last heard stub (u184 / #547 fills via scan_heard_note; do not block on that PR) ---
// One entry per channel, newest first, up to QUICKWATCH_MAX. Empty until the shared store lands.
enum { QW_HEARD_MAX = QUICKWATCH_MAX };

typedef struct {
	uint16_t number;
	uint16_t pos;
	uint8_t mode;
	uint32_t caller_id;
	uint32_t tg;
	char channel[CODEPLUG_NAME_LEN + 1];
	char caller[CODEPLUG_NAME_LEN + 1];
} qw_heard_ent_t;

static qw_heard_ent_t qw_heard[QW_HEARD_MAX];
static uint8_t qw_heard_n;
static uint8_t qw_heard_sel;	// selected row in the T2 list (0 = newest)
static bool qw_focus_heard;	// tall: Up/Down move the Last heard selection

// Hook: when u184 merges, call this (or scan_heard_note into the shared store) on each decode while Quick Watch
// listens. Until then the list stays empty and the section still draws its header.
void ui_quickwatch_heard_note(uint16_t number, uint16_t pos, uint8_t mode, uint32_t caller_id, uint32_t tg,
			      const char *channel, const char *caller)
{
	if (number == 0)
		return;
	unsigned i = 0;
	while (i < qw_heard_n && qw_heard[i].number != number)
		i++;
	qw_heard_ent_t e;
	if (i < qw_heard_n)
		e = qw_heard[i];
	else
		memset(&e, 0, sizeof e);
	e.number = number;
	e.pos = pos;
	e.mode = mode;
	e.caller_id = caller_id;
	e.tg = tg;
	if (channel != NULL)
		str_copy(e.channel, sizeof e.channel, channel);
	if (caller != NULL)
		str_copy(e.caller, sizeof e.caller, caller);
	if (i < qw_heard_n)
		memmove(&qw_heard[1], &qw_heard[0], i * sizeof qw_heard[0]);
	else if (qw_heard_n < QW_HEARD_MAX) {
		memmove(&qw_heard[1], &qw_heard[0], qw_heard_n * sizeof qw_heard[0]);
		qw_heard_n++;
	} else {
		memmove(&qw_heard[1], &qw_heard[0], (QW_HEARD_MAX - 1u) * sizeof qw_heard[0]);
	}
	qw_heard[0] = e;
	if (qw_heard_sel >= qw_heard_n && qw_heard_n > 0)
		qw_heard_sel = (uint8_t)(qw_heard_n - 1u);
}

void ui_quickwatch_heard_clear(void)
{
	qw_heard_n = 0;
	qw_heard_sel = 0;
	qw_focus_heard = false;
}

static bool qw_tall_heard(int free_after_bars)
{
	// Tall class only: room for a header + five medium/small rows (plan: ~157 px on 240x320i10x5)
	const ui_layout_t *L = &ui_layout;
	int need = L->tiny->h + 4 + 5 * (L->small->h + 4);
	return gfx_height() >= UI_TALL_PX && free_after_bars >= need;
}

static void qw_draw_ptt_line(int y, uint8_t ptt)
{
	const ui_layout_t *L = &ui_layout;
	char name[16];
	const quickwatch_pin_t *p = ptt < qw.count ? &qw.pin[ptt] : NULL;
	gfx_text(L->tiny, 0, y, TR(QUICKWATCH_PTT_LABEL, "PTT"), ui_col.dim);
	int x = gfx_text_width(L->tiny, TR(QUICKWATCH_PTT_LABEL, "PTT")) + L->tiny->w;
	if (p != NULL) {
		qw_pin_name(p, name, sizeof name);
		gfx_text(L->small, x, y - (L->small->h - L->tiny->h) / 2, ">", ui_col.fg);
		x += L->small->w + 2;
		gfx_text(L->small, x, y - (L->small->h - L->tiny->h) / 2, name, ui_col.fg);
	}
}

static void qw_draw_heard_section(int y0, int bottom)
{
	const ui_layout_t *L = &ui_layout;
	int w = gfx_width();
	gfx_hline(0, y0, w, ui_col.line);
	int y = y0 + 3;
	gfx_text(L->tiny, 0, y, TR(QUICKWATCH_LAST_HEARD, "Last heard"), ui_col.dim);
	const char *right = TR(QUICKWATCH_NEWEST_FIRST, "newest first");
	gfx_text(L->tiny, w - gfx_text_width(L->tiny, right), y, right, ui_col.line);
	y += L->tiny->h + 4;
	int row_h = L->small->h + 4;
	if (qw_heard_n == 0) {
		gfx_text(L->small, 1, y, TR(QUICKWATCH_HEARD_EMPTY, "-"), ui_col.line);
		return;
	}
	for (uint8_t i = 0; i < qw_heard_n && y + row_h <= bottom; i++) {
		bool focus = qw_focus_heard && i == qw_heard_sel;
		color_t fg = focus ? ui_col.focus_fg : ui_col.fg;
		color_t dim = focus ? ui_col.focus_fg : ui_col.dim;
		color_t priv = focus ? ui_col.focus_fg : ui_col.priv;
		if (focus)
			gfx_fill(0, y - 1, w, row_h, ui_col.focus);
		const qw_heard_ent_t *e = &qw_heard[i];
		char chn[16];
		size_t n = 0;
		while (e->channel[n] != 0 && n < 9)
			n++;
		memcpy(chn, e->channel, n);
		chn[n] = 0;
		if (chn[0] == 0) {
			sbuf_t b;
			sb_init(&b, chn, sizeof chn);
			sb_chr(&b, '#');
			sb_u32(&b, e->number, 1);
		}
		gfx_text(L->small, 1, y, chn, fg);
		int cx = 1 + 9 * L->small->w + 2;
		const char *caller = e->caller[0] != 0 ? e->caller : "-";
		gfx_text(L->small, cx, y, caller, e->caller[0] != 0 ? fg : ui_col.line);
		char tg[12];
		tg[0] = 0;
		if (e->tg != 0) {
			sbuf_t b;
			sb_init(&b, tg, sizeof tg);
			sb_str(&b, "TG ");
			sb_u32(&b, e->tg, 1);
		} else if (e->mode != RADIO_MODE_FM && e->mode != RADIO_MODE_DMR) {
			str_copy(tg, sizeof tg, ui_mode_name(e->mode));
		}
		if (tg[0] != 0)
			gfx_text(L->small, cx + 8 * L->small->w, y, tg, priv);
		(void)dim;
		y += row_h;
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
	// AUTO pill on the strip (Stage 2 ships Auto only)
	const char *mode = TR(QUICKWATCH_MODE_AUTO, "AUTO");
	int ph = L->small->h;
	int pw = gfx_text_width(L->small, mode) + 4;
	gfx_pill(L->small, w - pw - 1, 1, ph > 2 ? ph - 2 : ph, mode, ui_col.idle_fg, ui_col.idle);

	int hint_h = ui_st.hints ? L->small->h + 1 : 0;
	int free_h = h - y0 - hint_h;
	if (free_h < 5)
		free_h = 5;
	int rows = qw.count > 0 ? (int)qw.count : 1;
	if (rows > QUICKWATCH_MAX)
		rows = QUICKWATCH_MAX;

	// Fixed bar pitch from the font (plan: 24 px on tall, 17-ish on 160 class); leave leftover for PTT / T2
	int row_h = L->tiny->h + 5;
	if (row_h < 11)
		row_h = 11;
	if (row_h > 24)
		row_h = 24;
	int bars_h = rows * row_h;
	int ptt_h = L->small->h + 2;
	bool show_heard = qw_tall_heard(free_h - bars_h - ptt_h);
	if (!show_heard && free_h - ptt_h > bars_h) {
		// Short class: grow rows a little into leftover, still capped
		int grow = (free_h - ptt_h) / (rows > 0 ? rows : 1);
		if (grow > row_h && grow <= 24)
			row_h = grow;
		bars_h = rows * row_h;
	}

	// Color fade shades: keep them in the 4 bpp palette so AA edge grays do not steal them
	color_t fade_recent = qw_theme_blend(ui_col.rx, ui_col.bg, 1, 2);	// ~50% toward bg
	color_t fade_older = qw_theme_blend(ui_col.rx, ui_col.bg, 3, 4);	// ~75% toward bg
	if (gfx_bpp() > 1) {
		color_t keep[8] = {
			ui_col.rx, ui_col.fg, ui_col.line, ui_col.dim, ui_col.focus, ui_col.focus_fg,
			fade_recent, fade_older
		};
		gfx_palette_keep(keep, 8);
	}

	// Name + mode tag; meters use the rest (12 steps)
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
	int mode_x = L->tiny->w + 1 + 9 * L->tiny->w + 2;
	if (mode_x > meter_x - L->tiny->w * 3)
		mode_x = meter_x - L->tiny->w * 4;

	for (uint8_t i = 0; i < qw.count && i < QUICKWATCH_MAX; i++) {
		int y = y0 + (int)i * row_h;
		if (y + row_h > y0 + bars_h)
			break;
		int base = y + row_h - 2;
		char name[16];
		qw_pin_name(&qw.pin[i], name, sizeof name);
		if (i == ptt)
			gfx_text(L->tiny, 0, y + 1, ">", ui_col.fg);
		gfx_text(L->tiny, L->tiny->w + 1, y + 1, name, ui_col.fg);
		gfx_text(L->tiny, mode_x, y + 1, ui_mode_name(qw_pin_mode(&qw.pin[i])), ui_col.dim);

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
				if (gfx_bpp() == 1) {
					qw_draw_fade_mono(x, sy, step_w, sh, age, ui_col.rx);
				} else {
					color_t c = age == QW_FADE_RECENT ? fade_recent : fade_older;
					gfx_fill(x, sy, step_w, sh, c);
				}
			} else {
				// Style A empty step: 2 px baseline dot in `line`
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
	if (qw.count == 0) {
		gfx_text(L->small, 2, y0 + 2, TR(QUICKWATCH_TOAST_NO_PINS, "No pinned channels"), ui_col.dim);
	}

	int y_ptt = y0 + bars_h + 1;
	if (y_ptt + ptt_h < h - hint_h)
		qw_draw_ptt_line(y_ptt, ptt);
	if (show_heard) {
		int y_heard = y_ptt + ptt_h;
		if (y_heard < h - hint_h)
			qw_draw_heard_section(y_heard, h - hint_h);
	}

	ui_draw_hint(TR(QUICKWATCH_HINT_LIVE, "OK listen  Back exit"), false);
}

static void qw_live_draw(void)
{
	qw_draw_bars();
}

static bool qw_heard_go(uint8_t i)
{
	if (i >= qw_heard_n)
		return false;
	const qw_heard_ent_t *e = &qw_heard[i];
	if (e->number == 0)
		return false;
	radio_req_zone_pos(e->pos);
	ui_go_home();
	return true;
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
		if (qw_focus_heard && qw_heard_n > 0) {
			// OK on a Last heard row: go to that channel (no transmit), same idea as u184
			(void)qw_heard_go(qw_heard_sel);
			return true;
		}
		// OK: leave the bars for Home while Quick Watch keeps scanning the current pin
		ui_go_home();
		return true;
	}
	if (ev->action == ACT_NAV_UP || ev->action == ACT_NAV_DOWN) {
		// Hold Up/Down set to Quick Watch: another hold on the bars stops, same as the key
		if (ev->gesture == GESTURE_LONG && ui_st.hold_updown == UI_HOLD_UPDOWN_QUICK_WATCH) {
			qw_stop_session();
			ui_go_home();
			ui_toast(TR(QUICKWATCH_TOAST_STOPPED, "Quick Watch stopped"));
			return true;
		}
		// Tall T2: Up/Down select in Last heard when the section is shown
		int hint_h = ui_st.hints ? ui_layout.small->h + 1 : 0;
		int free_h = gfx_height() - ui_layout.strip_h - hint_h;
		int row_h = ui_layout.tiny->h + 5;
		if (row_h > 24)
			row_h = 24;
		int bars_h = (qw.count > 0 ? (int)qw.count : 1) * row_h;
		if (qw_tall_heard(free_h - bars_h - (ui_layout.small->h + 2))) {
			qw_focus_heard = true;
			if (qw_heard_n == 0)
				return true;
			if (ev->action == ACT_NAV_UP) {
				if (qw_heard_sel > 0)
					qw_heard_sel--;
			} else if (qw_heard_sel + 1u < qw_heard_n) {
				qw_heard_sel++;
			}
			return true;
		}
	}
	return false;
}

static void qw_live_enter(void)
{
	qw_refresh();
	qw_focus_heard = false;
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
	uint8_t listen = qw.at < qw.count ? qw.at : 0;
	uint8_t ptt = qw.ptt_at < qw.count ? qw.ptt_at : listen;
	uint32_t now = hal_millis();
	color_t fade_recent = qw_theme_blend(ui_col.rx, ui_col.bg, 3, 5);
	color_t fade_older = qw_theme_blend(ui_col.rx, ui_col.bg, 4, 5);
	if (gfx_bpp() > 1) {
		color_t keep[4] = { ui_col.rx, fade_recent, fade_older, ui_col.fg };
		gfx_palette_keep(keep, 4);
	}
	for (uint8_t i = 0; i < qw.count; i++) {
		int bx = x + (int)i * box_w;
		char dig[2] = { (char)('1' + i), 0 };
		bool here = i == listen;
		uint8_t age = quickwatch_fade_age(&qw.sig[i], now);
		color_t fill = ui_col.hint_bg;
		color_t fg = ui_col.dim;
		if (here) {
			fill = ui_col.rx;
			fg = ui_col.pill_fg;
		} else if (qw.sig[i].live != 0) {
			fill = gfx_bpp() > 1 ? fade_recent : ui_col.line;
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
