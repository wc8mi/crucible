// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Battery voltage graph since power-on (u241): plots measured battery voltage against elapsed time from the radio
// core's fixed-size RAM history (core/radio/battery.h), showing starting and current readings.
#include "config.h"
#if CONFIG_BATTERY_GRAPH
#include "board.h"
#include "fmt.h"
#include "ui_nav.h"
#include "ui_svc.h"

#define POLL_MS			500u
#define DEFAULT_LO_MV		6400u
#define DEFAULT_HI_MV		8400u
#define SCALE_STEP_MV		200u	// snap Y-axis ticks to 0.2 V so midpoint lands on an exact 0.1 V
#define SCALE_MIN_SPAN_MV	400u

static uint32_t last_seen_ms;
static uint32_t last_seen_s;
static uint16_t last_seen_mv;
static uint8_t last_seen_count;
static uint32_t last_poll_ms;

static void fmt_volts_2(sbuf_t *b, uint16_t mv)
{
	uint32_t cv = ((uint32_t)mv + 5u) / 10u;	// hundredths of a volt, rounded
	sb_u32(b, cv / 100u, 1);
	sb_chr(b, '.');
	sb_u32(b, cv % 100u, 2);
	sb_chr(b, 'V');
}

static void fmt_volts_1(sbuf_t *b, uint32_t mv)
{
	uint32_t dv = (mv + 50u) / 100u;	// tenths of a volt, rounded
	sb_u32(b, dv / 10u, 1);
	sb_chr(b, '.');
	sb_u32(b, dv % 10u, 1);
}

static void fmt_elapsed(char *buf, size_t cap, uint32_t s)
{
	sbuf_t b;
	sb_init(&b, buf, cap);
	if (s < 60u) {
		sb_u32(&b, s, 1);
		sb_chr(&b, 's');
	} else if (s < 3600u) {
		sb_u32(&b, s / 60u, 1);
		sb_chr(&b, 'm');
		if (s < 600u && s % 60u != 0u) {
			sb_u32(&b, s % 60u, 1);
			sb_chr(&b, 's');
		}
	} else if (s < 86400u) {
		sb_u32(&b, s / 3600u, 1);
		sb_chr(&b, 'h');
		uint32_t rem_m = (s % 3600u) / 60u;
		if (rem_m != 0u) {
			sb_u32(&b, rem_m, 1);
			sb_chr(&b, 'm');
		}
	} else {
		sb_u32(&b, s / 86400u, 1);
		sb_chr(&b, 'd');
		uint32_t rem_h = (s % 86400u) / 3600u;
		if (rem_h != 0u) {
			sb_u32(&b, rem_h, 1);
			sb_chr(&b, 'h');
		}
	}
}

static void draw_line(int x0, int y0, int x1, int y1, color_t c)
{
	int dx = x1 >= x0 ? x1 - x0 : x0 - x1;
	int dy = y1 >= y0 ? y1 - y0 : y0 - y1;
	int sx = x0 < x1 ? 1 : -1;
	int sy = y0 < y1 ? 1 : -1;
	int err = dx - dy;
	for (;;) {
		gfx_pixel(x0, y0, c);
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = err * 2;
		if (e2 > -dy) {
			err -= dy;
			x0 += sx;
		}
		if (e2 < dx) {
			err += dx;
			y0 += sy;
		}
	}
}

static uint16_t bucket_mv(const batt_hist_view_t *h, uint8_t i)
{
	if (i + 1u == h->count && h->current_mv != 0u)
		return h->current_mv;
	return h->mv[i];
}

static void scale_range(const batt_hist_view_t *h, uint32_t *lo, uint32_t *hi)
{
	uint16_t lo_s = UINT16_MAX, hi_s = 0;
	for (uint8_t i = 0; i < h->count; i++) {
		uint16_t v = bucket_mv(h, i);
		if (v == 0u)
			continue;
		if (v < lo_s)
			lo_s = v;
		if (v > hi_s)
			hi_s = v;
	}
	if (hi_s == 0u) {
		*lo = board.battery_critical_mv != 0u ? board.battery_critical_mv : DEFAULT_LO_MV;
		*hi = DEFAULT_HI_MV > *lo ? DEFAULT_HI_MV : *lo + 2000u;
		*lo = (*lo / SCALE_STEP_MV) * SCALE_STEP_MV;
		*hi = ((*hi + SCALE_STEP_MV - 1u) / SCALE_STEP_MV) * SCALE_STEP_MV;
		if (*hi <= *lo)
			*hi = *lo + SCALE_MIN_SPAN_MV;
		return;
	}
	*lo = (lo_s / SCALE_STEP_MV) * SCALE_STEP_MV;
	*hi = ((hi_s + SCALE_STEP_MV - 1u) / SCALE_STEP_MV) * SCALE_STEP_MV;
	if (*hi - *lo < SCALE_MIN_SPAN_MV) {
		uint32_t mid = ((*lo + *hi) / 2u / SCALE_STEP_MV) * SCALE_STEP_MV;
		*lo = mid >= SCALE_STEP_MV ? mid - SCALE_STEP_MV : 0u;
		*hi = *lo + SCALE_MIN_SPAN_MV;
	}
}

static void draw_tick(const font_t *font, int y, uint32_t mv)
{
	char text[8];
	sbuf_t b;
	sb_init(&b, text, sizeof text);
	fmt_volts_1(&b, mv);
	gfx_text(font, 0, y, text, ui_col.dim);
}

static void graph_draw(void)
{
	const radio_view_t *v = ui_view();
	batt_hist_view_t h;
	bool have = ui_svc_batt_history(&h);
	char elapsed[16] = "";
	if (have)
		fmt_elapsed(elapsed, sizeof elapsed, h.elapsed_s);

	gfx_clear(ui_col.bg);
	int y = ui_draw_top(v, &ui_st, TR(BATT_GRAPH_TITLE, "Battery graph"), have ? elapsed : NULL) + 2;

	char left_s[24], right_s[24];
	sbuf_t b;
	sb_init(&b, left_s, sizeof left_s);
	sb_str(&b, TR(BATT_GRAPH_START, "Start"));
	sb_chr(&b, ' ');
	if (have && h.start_mv != 0u)
		fmt_volts_2(&b, h.start_mv);
	else
		sb_str(&b, "--");

	sb_init(&b, right_s, sizeof right_s);
	sb_str(&b, TR(BATT_GRAPH_NOW, "Now"));
	sb_chr(&b, ' ');
	if (have && h.current_mv != 0u)
		fmt_volts_2(&b, h.current_mv);
	else
		sb_str(&b, "--");

	int w = gfx_width();
	const font_t *font = ui_layout.small;
	const font_t *tick = ui_layout.tiny;
	if (gfx_text_width(font, left_s) + gfx_text_width(font, right_s) + 4 > w)
		font = tick;
	gfx_text(font, 0, y, left_s, ui_col.fg);
	gfx_text(font, w - gfx_text_width(font, right_s), y, right_s, ui_col.fg);

	uint32_t lo_mv, hi_mv;
	scale_range(&h, &lo_mv, &hi_mv);
	int left = gfx_text_width(tick, hi_mv >= 10000u ? "16.0" : "9.9") + 3;
	int right = w - 1;
	int top = y + font->h + 3;
	int bottom = ui_layout.hint_y - tick->h - 3;

	if (bottom > top && right > left) {
		int mid = (top + bottom) / 2;
		gfx_hline(left, top, right - left + 1, ui_col.line);
		gfx_hline(left, mid, right - left + 1, ui_col.line);
		gfx_hline(left, bottom, right - left + 1, ui_col.line);
		gfx_vline(left, top, bottom - top + 1, ui_col.line);

		int mid_y = mid - tick->h / 2;
		int bot_y = bottom - tick->h;
		draw_tick(tick, top, hi_mv);
		if (mid_y >= top + tick->h && mid_y + tick->h <= bot_y)
			draw_tick(tick, mid_y, (lo_mv + hi_mv) / 2u);
		if (bot_y >= top + tick->h)
			draw_tick(tick, bot_y, lo_mv);

		if (!have) {
			const char *wait = TR(BATT_GRAPH_WAITING, "Waiting for sample");
			char fit[32];
			gfx_text_fit(tick, wait, right - left - 2, fit, sizeof fit);
			int tx = left + (right - left - gfx_text_width(tick, fit)) / 2;
			gfx_text(tick, tx > left ? tx : left + 1, mid - tick->h / 2, fit, ui_col.dim);
		} else if (h.count == 1u) {
			uint16_t mv = bucket_mv(&h, 0);
			int py = mv <= lo_mv ? bottom : mv >= hi_mv ? top :
				top + (int)((hi_mv - mv) * (uint32_t)(bottom - top) / (hi_mv - lo_mv));
			gfx_pixel(left + 1, py, ui_col.rx);
			if (py > top)
				gfx_pixel(left + 1, py - 1, ui_col.rx);
			if (py < bottom)
				gfx_pixel(left + 1, py + 1, ui_col.rx);
			if (left + 2 <= right)
				gfx_pixel(left + 2, py, ui_col.rx);
		} else {
			int last_x = -1, last_y = 0;
			uint32_t span = (uint32_t)(h.count - 1u);
			for (uint8_t i = 0; i < h.count; i++) {
				uint16_t mv = bucket_mv(&h, i);
				if (mv == 0u) {
					last_x = -1;
					continue;
				}
				int x = left + (int)((uint32_t)i * (uint32_t)(right - left) / span);
				int py = mv <= lo_mv ? bottom : mv >= hi_mv ? top :
					top + (int)((hi_mv - mv) * (uint32_t)(bottom - top) / (hi_mv - lo_mv));
				if (last_x < 0) {
					gfx_pixel(x, py, ui_col.rx);
					if (i + 1u >= h.count || bucket_mv(&h, i + 1u) == 0u) {
						if (py > top)
							gfx_pixel(x, py - 1, ui_col.rx);
						if (py < bottom)
							gfx_pixel(x, py + 1, ui_col.rx);
						if (x > left)
							gfx_pixel(x - 1, py, ui_col.rx);
						if (x < right)
							gfx_pixel(x + 1, py, ui_col.rx);
					}
				} else {
					draw_line(last_x, last_y, x, py, ui_col.rx);
				}
				last_x = x;
				last_y = py;
			}
		}

		gfx_text(tick, left, bottom + 1, "0", ui_col.dim);
		if (have)
			gfx_text(tick, w - gfx_text_width(tick, elapsed), bottom + 1, elapsed, ui_col.dim);
	}

	ui_draw_bottom(&ui_st, TR(HINT_BACK, "Back"));
	ui_draw_banner(&ui_st);
}

static bool graph_key(const input_event_t *ev)
{
	(void)ev;
	return false;
}

static void graph_enter(void)
{
	last_poll_ms = 0;
	batt_hist_view_t h;
	if (ui_svc_batt_history(&h)) {
		last_seen_ms = h.last_ms;
		last_seen_s = h.elapsed_s;
		last_seen_mv = h.current_mv;
		last_seen_count = h.count;
	} else {
		last_seen_ms = 0;
		last_seen_s = 0;
		last_seen_mv = 0;
		last_seen_count = 0;
	}
}

void ui_batt_graph_reset(void)
{
	last_seen_ms = 0;
	last_seen_s = 0;
	last_seen_mv = 0;
	last_seen_count = 0;
	last_poll_ms = 0;
}

void ui_batt_graph_tick(uint32_t now_ms)
{
	if (last_poll_ms != 0u && now_ms - last_poll_ms < POLL_MS)
		return;
	last_poll_ms = now_ms != 0u ? now_ms : 1u;
	batt_hist_view_t h;
	if (ui_svc_batt_history(&h) &&
	    (h.last_ms != last_seen_ms || h.elapsed_s != last_seen_s ||
	     h.current_mv != last_seen_mv || h.count != last_seen_count)) {
		last_seen_ms = h.last_ms;
		last_seen_s = h.elapsed_s;
		last_seen_mv = h.current_mv;
		last_seen_count = h.count;
		ui_dirty();
	}
}

const ui_scr_def_t ui_batt_graph_screen = {
	.name = "battery-graph", .prefix = TRN(BATT_GRAPH_TITLE, "Battery graph"),
	.draw = graph_draw, .key = graph_key, .enter = graph_enter,
};
#endif
