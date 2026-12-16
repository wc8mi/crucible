// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Battery monitor (docs/spec/radio-features.md 5): the board's battery voltage against its low and critical levels,
// with hysteresis and repeat warnings, and the backlight level that follows from idle time and battery state. Pure
// logic: the radio core feeds it readings (never during or just after a transmission, whose load pulls the voltage
// down) and acts on what it returns.
#ifndef RADIO_BATTERY_H
#define RADIO_BATTERY_H

#include <stdint.h>
#include <stdbool.h>
#include "config.h"

typedef enum { BATT_OK, BATT_LOW, BATT_CRITICAL } batt_level_t;
typedef enum { BATT_EV_NONE, BATT_EV_LOW, BATT_EV_CRITICAL } batt_event_t;

#define BATT_HYST_MV		200	// back to a better level only this far above the threshold
#define BATT_CONFIRM		3	// readings in a row below a threshold before the level drops
#define BATT_LOW_REPEAT_MS	120000	// warning again while low
#define BATT_CRIT_REPEAT_MS	30000	// ... and while critical
#define BATT_DIM_PCT		30	// backlight cap while the battery is low or critical

#if CONFIG_BATTERY_GRAPH
#define BATT_HIST_MAX		48u	// fixed RAM buckets (even: adjacent pairs fold on rescale)
#define BATT_HIST_BASE_S	1u	// initial bucket span in seconds (doubles when full)

// Session battery voltage history kept in RAM only (cleared on restart, never written to flash). Bucket 0 always keeps
// start_mv so the first sample stays visible across long runs as older buckets fold together. Elapsed time is
// accumulated in whole seconds with a millisecond remainder so runs past 2^32 ms (~49.7 days) never wrap.
typedef struct {
	uint16_t mv[BATT_HIST_MAX];	// bucket averages in mV; mv[0] stays start_mv; 0 = unsampled gap
	uint32_t last_ms;		// timestamp of the most recent accepted sample (wraps mod 2^32)
	uint32_t elapsed_s;		// monotonic elapsed time since the first sample, in seconds
	uint32_t bucket_s;		// current width of one bucket in seconds
	uint32_t cur_sum;		// sum of mV readings in the active bucket
	uint16_t start_mv;		// first measured voltage (preserved across rescales)
	uint16_t current_mv;		// most recent measured voltage
	uint16_t cur_n;			// number of readings in the active bucket
	uint16_t elapsed_rem_ms;	// sub-second carry into elapsed_s (0..999 ms)
	uint8_t count;			// active buckets (0..BATT_HIST_MAX)
} batt_hist_t;

// Read-only snapshot published to the UI task (under view_lock)
typedef struct {
	uint16_t mv[BATT_HIST_MAX];
	uint32_t elapsed_s;
	uint32_t bucket_s;
	uint32_t last_ms;
	uint16_t start_mv;
	uint16_t current_mv;
	uint8_t count;
} batt_hist_view_t;
#endif

typedef struct {
	uint8_t level;		// batt_level_t
	uint8_t below;		// readings in a row below the next level's threshold
	uint16_t mv;		// last reading
	uint32_t warned_ms;	// last warning, 0 = none at this level
	uint32_t critical_ms;	// when the level became critical, 0 = not critical
#if CONFIG_BATTERY_GRAPH
	batt_hist_t hist;	// voltage history since power-on (cleared in batt_init)
#endif
} batt_t;

void batt_init(batt_t *b);
#if CONFIG_BATTERY_GRAPH
void batt_hist_init(batt_hist_t *h);
void batt_hist_record(batt_hist_t *h, uint16_t mv, uint32_t now_ms);
void batt_hist_snapshot(const batt_hist_t *h, batt_hist_view_t *out);
#endif
// One reading (mV, 0 = none: ignored). low_mv / crit_mv from the board, 0 = that warning off. Returns a warning to
// sound now (a new level, or the repeat interval elapsed)
batt_event_t batt_update(batt_t *b, uint16_t mv, uint16_t low_mv, uint16_t crit_mv, uint32_t now_ms);
// How long the battery has been critical (0 = not)
uint32_t batt_critical_for(const batt_t *b, uint32_t now_ms);

// Backlight percent: brightness while active, a fifth of it (at least 5) after dim_s without activity, off after off_s
// (0 = never dims / never goes off), capped at BATT_DIM_PCT when the battery is low or critical
uint8_t batt_backlight_pct(uint8_t brightness, uint16_t dim_s, uint16_t off_s, uint32_t idle_ms, uint8_t level);
// The keypad light (hal_display_t.set_key_light): on only while the backlight is at the set brightness, so off when it
// dims, goes off or is capped on a low battery
bool batt_key_light(uint8_t pct, uint8_t brightness);

#endif
