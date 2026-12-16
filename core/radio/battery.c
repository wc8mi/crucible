// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Battery monitor (battery.h)
#include <string.h>
#include "radio/battery.h"

void batt_init(batt_t *b)
{
	memset(b, 0, sizeof(*b));
}

#if CONFIG_BATTERY_GRAPH
void batt_hist_init(batt_hist_t *h)
{
	memset(h, 0, sizeof(*h));
}

static void batt_hist_fold(batt_hist_t *h)
{
	// Keep bucket 0 pinned to start_mv so the initial voltage stays at t = 0 across every rescale
	h->mv[0] = h->start_mv;
	for (uint8_t i = 1; i < BATT_HIST_MAX / 2u; i++) {
		uint8_t lo = (uint8_t)(2u * i);
		uint16_t a = lo < h->count ? h->mv[lo] : 0u;
		uint16_t b = (uint8_t)(lo + 1u) < h->count ? h->mv[lo + 1u] : 0u;
		if (a != 0u && b != 0u) {
			h->mv[i] = (uint16_t)(((uint32_t)a + b + 1u) / 2u);
		} else {
			h->mv[i] = a != 0u ? a : b;
		}
	}
	for (uint8_t i = BATT_HIST_MAX / 2u; i < BATT_HIST_MAX; i++) {
		h->mv[i] = 0u;
	}
	h->count = (uint8_t)((h->count + 1u) / 2u);
	if (h->count == 0u) {
		h->count = 1u;
	}
	h->bucket_s *= 2u;
	uint16_t last = h->mv[h->count - 1u];
	h->cur_sum = last;
	h->cur_n = last != 0u ? 1u : 0u;
}

void batt_hist_record(batt_hist_t *h, uint16_t mv, uint32_t now_ms)
{
	if (mv == 0u) {
		return;
	}
	if (h->count == 0u) {
		h->last_ms = now_ms;
		h->elapsed_s = 0u;
		h->elapsed_rem_ms = 0u;
		h->bucket_s = BATT_HIST_BASE_S;
		h->start_mv = mv;
		h->current_mv = mv;
		h->mv[0] = mv;
		h->cur_sum = mv;
		h->cur_n = 1u;
		h->count = 1u;
		return;
	}
	uint32_t dt_ms = now_ms - h->last_ms;
	if (dt_ms >= 0x80000000u) {
		return;	// non-monotonic timestamp: leave recorded history, last_ms, and current_mv intact
	}
	uint32_t total_ms = (uint32_t)h->elapsed_rem_ms + dt_ms;
	uint32_t add_s = total_ms / 1000u;
	h->elapsed_rem_ms = (uint16_t)(total_ms % 1000u);
	if (h->elapsed_s <= UINT32_MAX - add_s) {
		h->elapsed_s += add_s;
	} else {
		h->elapsed_s = UINT32_MAX;
	}
	h->last_ms = now_ms;
	h->current_mv = mv;
	if (h->bucket_s == 0u) {
		h->bucket_s = BATT_HIST_BASE_S;
	}
	uint32_t idx = h->elapsed_s / h->bucket_s;
	while (idx >= BATT_HIST_MAX && h->bucket_s <= UINT32_MAX / 2u) {
		batt_hist_fold(h);
		idx = h->elapsed_s / h->bucket_s;
	}
	if (idx >= BATT_HIST_MAX) {
		idx = BATT_HIST_MAX - 1u;
	}
	if (idx < (uint32_t)(h->count - 1u)) {
		return;
	}
	if (idx == (uint32_t)(h->count - 1u)) {
		if (idx == 0u) {
			h->mv[0] = h->start_mv;
			return;
		}
		if (h->cur_n < UINT16_MAX && h->cur_sum <= UINT32_MAX - mv) {
			h->cur_sum += mv;
			h->cur_n++;
			h->mv[idx] = (uint16_t)((h->cur_sum + h->cur_n / 2u) / h->cur_n);
		}
		return;
	}
	for (uint8_t j = h->count; j < (uint8_t)idx; j++) {
		h->mv[j] = 0u;
	}
	h->mv[idx] = mv;
	h->cur_sum = mv;
	h->cur_n = 1u;
	h->count = (uint8_t)(idx + 1u);
}

void batt_hist_snapshot(const batt_hist_t *h, batt_hist_view_t *out)
{
	memcpy(out->mv, h->mv, sizeof(out->mv));
	out->elapsed_s = h->elapsed_s;
	out->bucket_s = h->bucket_s;
	out->last_ms = h->last_ms;
	out->start_mv = h->start_mv;
	out->current_mv = h->current_mv;
	out->count = h->count;
}
#endif

static void set_level(batt_t *b, uint8_t level, uint32_t now_ms)
{
	b->level = level;
	b->below = 0;
	b->warned_ms = 0;
	b->critical_ms = level == BATT_CRITICAL ? (now_ms != 0 ? now_ms : 1) : 0;
}

batt_event_t batt_update(batt_t *b, uint16_t mv, uint16_t low_mv, uint16_t crit_mv, uint32_t now_ms)
{
	if (mv == 0) {
		return BATT_EV_NONE;
	}
	b->mv = mv;
#if CONFIG_BATTERY_GRAPH
	batt_hist_record(&b->hist, mv, now_ms);
#endif

	// Recovery (a charger, a fresh battery): straight up once clear of the hysteresis
	if (b->level == BATT_CRITICAL && (crit_mv == 0 || mv >= crit_mv + BATT_HYST_MV)) {
		set_level(b, (low_mv != 0 && mv < low_mv + BATT_HYST_MV) ? BATT_LOW : BATT_OK, now_ms);
	}
	if (b->level == BATT_LOW && (low_mv == 0 || mv >= low_mv + BATT_HYST_MV)) {
		set_level(b, BATT_OK, now_ms);
	}

	// Falling: BATT_CONFIRM readings in a row below the threshold (one sag is not a flat battery)
	uint8_t worse = b->level;
	if (crit_mv != 0 && mv < crit_mv) {
		worse = BATT_CRITICAL;
	} else if (low_mv != 0 && mv < low_mv) {
		worse = BATT_LOW;
	}
	if (worse > b->level) {
		if (++b->below >= BATT_CONFIRM) {
			set_level(b, worse, now_ms);
		}
	} else {
		b->below = 0;
	}

	if (b->level == BATT_OK) {
		return BATT_EV_NONE;
	}
	uint32_t repeat = b->level == BATT_CRITICAL ? BATT_CRIT_REPEAT_MS : BATT_LOW_REPEAT_MS;
	if (b->warned_ms == 0 || now_ms - b->warned_ms >= repeat) {
		b->warned_ms = now_ms != 0 ? now_ms : 1;
		return b->level == BATT_CRITICAL ? BATT_EV_CRITICAL : BATT_EV_LOW;
	}
	return BATT_EV_NONE;
}

uint32_t batt_critical_for(const batt_t *b, uint32_t now_ms)
{
	return b->critical_ms != 0 ? now_ms - b->critical_ms : 0;
}

uint8_t batt_backlight_pct(uint8_t brightness, uint16_t dim_s, uint16_t off_s, uint32_t idle_ms, uint8_t level)
{
	uint8_t pct = brightness > 100 ? 100 : brightness;
	if (off_s != 0 && idle_ms >= (uint32_t)off_s * 1000u) {
		return 0;
	}
	if (dim_s != 0 && idle_ms >= (uint32_t)dim_s * 1000u) {
		uint8_t dim = pct / 5;
		pct = dim < 5 ? 5 : dim;
	}
	if (level != BATT_OK && pct > BATT_DIM_PCT) {
		pct = BATT_DIM_PCT;
	}
	return pct;
}

bool batt_key_light(uint8_t pct, uint8_t brightness)
{
	uint8_t full = brightness > 100 ? 100 : brightness;
	return pct != 0 && pct >= full;
}
