// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The debug link's PATUNE command (core/debuglink/debuglink_patune.c, docs/spec/debuglink.md 3.31) against a fake
// board with two bands of two rows: the description text, a band's values, a stored table sent a row at a time and
// committed (every request within DL_REQ_MAX, a row missing refused), the levels the rows don't make, the board's refusals passed on (range, order,
// store), no write while transmitting, back to factory; built again with PATUNE_NONE_BOARD for a board without tuning
// (paTuneDlTestNone).
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_frame.h"
#include "hal_time.h"
#include "fuzz.h"
#include "radio/radio.h"
#include "settings/settings.h"

static int failures;

// radio_pa_ext_lock: held across the owner check and every guided arm (blocker 3, PR #582 round 2)
static int pa_lock_depth;
void radio_pa_ext_lock(void) { pa_lock_depth++; }
void radio_pa_ext_unlock(void) { pa_lock_depth--; }

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static uint8_t radio_state = RS_IDLE;
static channel_t channel;

radio_state_t radio_get_state(void)
{
	return (radio_state_t)radio_state;
}

void radio_get_channel_profile(channel_t *ch)
{
	*ch = channel;
}

uint32_t hal_millis(void)
{
	return 1234;
}

#ifndef PATUNE_NONE_BOARD
#define ROWS	2u
static const uint32_t hz_a[3] = { 400000000u, 410000000u, 420000000u };
static const uint32_t hz_b[2] = { 136000000u, 145500000u };
static const pa_tune_band_t bands[2] = {
	{ "UHF", 3, hz_a, 28, 218, 0 },
	{ "VHF", 2, hz_b, 55, 218, 56 },	// first_min told; UHF leaves it at 0 (min)
};
static const char *const rows[ROWS] = { "5 W", "40 W" };
static const pa_tune_guide_point_t guide_point = { 446000000u, 440000000u, 450000000u };

static uint16_t own_tab[2][ROWS][3];
static bool store_fails, ignored_b;
static int clears;

static uint16_t factory(uint8_t b, uint8_t r, uint8_t i) { return (uint16_t)(60u + 100u * r + 10u * i + b); }
static uint16_t own(uint8_t b, uint8_t r, uint8_t i) { return own_tab[b][r][i]; }
static uint16_t level_drive(uint8_t b, uint8_t i, uint8_t l) { return (uint16_t)(1000u * (l + 1u) + 10u * i + b); }
static bool ignored(uint8_t b) { return b == 1 && ignored_b; }
static bool fixed_on;
static bool level_fixed(uint8_t l) { return fixed_on && l != 1u; }
static bool row_used(uint8_t b, uint8_t r) { return b != 1u || r != 0u; }
static uint16_t trial_step, saved_steps[3];
static uint32_t saved_hz;

static uint16_t guide_get(uint8_t point, uint32_t *hz, uint16_t *values, bool *tested, bool *saved)
{
	CHECK(point == 0);
	if (*hz == 0u) *hz = saved_hz ? saved_hz : guide_point.hz;
	memcpy(values, saved_steps, sizeof saved_steps);
	*tested = false;
	*saved = *hz == saved_hz;
	return 154u;
}

static pa_tune_result_t guide_set(uint8_t point, uint32_t hz, const uint16_t *values)
{
	CHECK(point == 0);
	saved_hz = hz;
	memcpy(saved_steps, values, sizeof saved_steps);
	return PA_TUNE_OK;
}

static int guide_unlocked_arms;
static bool guide_test(uint8_t point, uint32_t hz, uint16_t step, bool dmr, uint32_t now)
{
	if (pa_lock_depth != 1)
		guide_unlocked_arms++;
	CHECK(point == 0 && now == 1234);
	CHECK(step == 0 || (hz == guide_point.hz && !dmr));
	trial_step = step;
	return true;
}

static const pa_tune_guided_t guide = {
	.count = 1, .points = &guide_point, .get = guide_get, .set = guide_set, .test = guide_test,
};

static pa_tune_result_t set(uint8_t b, const uint16_t *v)
{
	for (uint8_t r = 0; r < ROWS; r++) {
		for (uint8_t i = 0; i < bands[b].points; i++) {
			uint16_t x = v[r * bands[b].points + i];
			if (x != PA_TUNE_NONE && (x < bands[b].min || x > bands[b].max))
				return PA_TUNE_RANGE;
		}
	}
	for (uint8_t i = 0; i < bands[b].points; i++) {
		uint16_t lo = v[i] != PA_TUNE_NONE ? v[i] : factory(b, 0, i);
		uint16_t hi = v[bands[b].points + i] != PA_TUNE_NONE ? v[bands[b].points + i] : factory(b, 1, i);
		if (hi <= lo)
			return PA_TUNE_ORDER;
	}
	if (store_fails)
		return PA_TUNE_STORE;
	for (uint8_t r = 0; r < ROWS; r++)
		for (uint8_t i = 0; i < bands[b].points; i++)
			own_tab[b][r][i] = v[r * bands[b].points + i];
	return PA_TUNE_OK;
}

static bool clear(void)
{
	clears++;
	memset(own_tab, 0xFF, sizeof own_tab);
	return true;
}

static hal_pa_tune_t tune = {	// row_used set by the test
	.rows = ROWS, .row_names = rows, .band_count = 2, .bands = bands, .levels = 3, .unit = "drive step",
	.factory = factory, .own = own, .set = set, .clear = clear, .level_drive = level_drive, .ignored = ignored,
	.level_fixed = level_fixed,
};

#if CONFIG_PA_LEVEL_GUIDE
static uint8_t keepalive, level_state;
static bool claim_ok = true, claimed;
static unsigned level_writes;
static settings_pa_profile_t profile;
static settings_pa_profile_t slots[SETTINGS_PA_PROFILES];
static uint8_t level_dip_mode; // 0: normal, 1: 700/650/900, 2: 600/900/800

bool radio_pa_drive_bounds_for(uint32_t hz, uint8_t level, const uint16_t *proposed,
			       uint16_t *drive, uint16_t *min, uint16_t *max)
{
	CHECK(hz == guide_point.hz);
	if (level_dip_mode != 0u) {
		static const uint16_t dip_tbl[2][3] = {
			{ 700, 650, 900 },
			{ 600, 900, 800 },
		};
		const uint16_t *base = dip_tbl[level_dip_mode - 1u];
		if (level >= 3u) return false;
		uint16_t lo = level_dip_mode == 1u ? 500u : 400u;
		uint16_t hi = base[2]; // nominal top level's drive
		for (int i = (int)level - 1; i >= 0; i--) {
			uint16_t pe = (proposed != NULL && proposed[i] != 0u) ? proposed[i] : base[i];
			if (pe > lo) lo = pe;
		}
		for (uint8_t n = (uint8_t)(level + 1u); n < 3u; n++) {
			uint16_t ne = (proposed != NULL && proposed[n] != 0u) ? proposed[n] : base[n];
			if (ne < hi) hi = ne;
		}
		*drive = base[level];
		if (lo > hi) {
			*min = 0;
			*max = 0;
			return false;
		}
		*min = lo;
		*max = hi;
		return true;
	}
	*drive = level == 0 ? 600 : 0;
	*min = level == 0 ? 500 : 0;
	*max = level == 0 ? 799 : 0;
	return *drive != 0;
}

bool radio_pa_drive_bounds(uint32_t hz, uint8_t level, uint16_t *drive, uint16_t *min, uint16_t *max)
{
	return radio_pa_drive_bounds_for(hz, level, NULL, drive, min, max);
}

bool radio_pa_drive_free(uint32_t hz, uint16_t *warn)
{
	(void)hz;
	(void)warn;
	return false;
}

uint8_t radio_pa_drive_alias(uint32_t hz, uint8_t level)
{
	CHECK(hz == guide_point.hz);
	if (level_dip_mode)
		return level;
	return level == 1 ? 0 : level;
}

static bool drive_set(uint16_t drive) { return drive <= 900; }
static uint16_t drive_level(uint32_t hz, uint8_t power) { return hz == guide_point.hz && power == 0 ? 600 : 0; }
static const hal_radio_t rf = { .tx_drive = drive_set, .tx_drive_level = drive_level };
static const char *const level_names[] = { "Low", "Low", "High" };
void radio_req_pa_keepalive(uint8_t token) { keepalive = token; }
#if CONFIG_PA_LEVEL_MENU
static unsigned restored;
void radio_req_pa_restored(void) { restored++; }
#endif
uint16_t radio_pa_trial_status(void) { return (11u << 8) | level_state; }
bool radio_req_pa_trial(uint32_t hz, uint8_t level, uint16_t drive, uint8_t token, bool pulse)
{
	CHECK(hz == guide_point.hz && level == 0 && token == 11 && !pulse);
	CHECK(drive == 0 || drive == 650);
	return true;
}

void settings_pa_profile(uint32_t hz, settings_pa_profile_t *out)
{
	CHECK(hz == guide_point.hz);
	*out = profile;
}

bool radio_pa_store_begin(uint32_t hz)
{
	CHECK(hz == guide_point.hz && !claimed);
	claimed = claim_ok;
	return claimed;
}

void radio_pa_store_end(void)
{
	CHECK(claimed);
	claimed = false;
}

bool settings_pa_store(const settings_pa_profile_t *want, const uint16_t *expected, uint32_t now)
{
	CHECK(claimed && now == 1234 && want->hz == guide_point.hz);
	if (memcmp(expected, profile.drive, sizeof(profile.drive)) != 0)
		return false;
	profile = *want;
	level_writes++;
	return true;
}

bool settings_pa_slots(settings_pa_profile_t out[SETTINGS_PA_PROFILES])
{
	memcpy(out, slots, sizeof slots);
	return true;
}

bool settings_pa_store_slot(uint8_t slot, const settings_pa_profile_t *want,
			    const settings_pa_profile_t *expected, uint32_t now)
{
	CHECK(claimed && now == 1234 && want->hz == guide_point.hz && slot < SETTINGS_PA_PROFILES);
	if (slots[slot].hz != expected->hz ||
	    memcmp(slots[slot].drive, expected->drive, sizeof expected->drive) != 0)
		return false;
	slots[slot] = *want;
	level_writes++;
	return true;
}

static unsigned restore_writes;
static uint8_t restore_flags = 0xFFu;
static uint32_t restore_token;
bool settings_pa_restore_slot(uint8_t slot, const settings_pa_profile_t *want,
			      const settings_pa_profile_t *expected, uint8_t restore, uint32_t token, uint32_t now)
{
	if (!settings_pa_store_slot(slot, want, expected, now))
		return false;
	restore_writes++;
	restore_flags = restore;
	restore_token = token;
	return true;
}

static unsigned block_writes;
static uint32_t block_sum_sent;
bool settings_pa_store_slot_block(uint8_t slot, const settings_pa_profile_t *want,
				  const settings_pa_profile_t *expected, uint32_t block_sum, uint32_t now)
{
	if (!settings_pa_store_slot(slot, want, expected, now))
		return false;
	block_writes++;
	block_sum_sent = block_sum;
	return true;
}

#if CONFIG_PA_LEVEL_MENU
static bool menu_owned;
bool radio_pa_menu_owns(void) { return menu_owned; }
#endif
#endif

const board_t board = { .name = "test", .pa_tune = &tune,
#if CONFIG_PA_LEVEL_GUIDE
	.radio = &rf, .power_count = 3, .power_names = level_names,
#endif
};
#else
const board_t board = { .name = "test" };
#endif

static uint8_t out[1100];

static size_t cmd(const uint8_t *req, uint16_t len)
{
	memset(out, 0, sizeof out);
	return debuglink_cmd_patune(req, len, out, sizeof out);
}

#ifndef PATUNE_NONE_BOARD
static bool has(const char *s)
{
	return strstr((const char *)out + 1, s) != NULL;
}

static bool has_info(const char *s)
{
	const uint8_t info[] = { DL_PATUNE_OP_INFO };
	return cmd(info, sizeof info) > 1 && out[0] == DL_ST_OK && has(s);
}

#if CONFIG_PA_LEVEL_GUIDE
static void test_levels(void)
{
	const uint32_t hz = guide_point.hz;
	const uint8_t info[] = { DL_PATUNE_OP_LEVEL_INFO, 11 };
	channel = (channel_t){ .rx_hz = hz, .tx_hz = hz, .mode = RADIO_MODE_FM };
	CHECK(cmd(info, 1) > 1 && out[0] == DL_ST_OK && keepalive == 0);
	CHECK(has("level.0=600|500|799|0|Low\n") && has("alias.1=0\n"));
	CHECK(cmd(info, 2) > 1 && out[0] == DL_ST_OK && keepalive == 11);
	uint8_t invalid[] = { DL_PATUNE_OP_LEVEL_INFO, 0 };
	CHECK(cmd(invalid, 2) == 1 && out[0] == DL_ST_BAD_ARG);

	// Computer-keyed timed TX (pulse=1) is refused; manual PTT (pulse=0) within bounds succeeds.
	uint8_t trial[] = { DL_PATUNE_OP_LEVEL_TRIAL, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 0, 650u & 255u, 650u >> 8, 11, 1 };
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_REFUSED);
	trial[9] = 0;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_OK);
	// Out-of-bounds or aliased manual trials are rejected synchronously.
	trial[6] = 499u & 255u;
	trial[7] = 499u >> 8;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	trial[6] = 800u & 255u;
	trial[7] = 800u >> 8;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	trial[5] = 1;
	trial[6] = 650u & 255u;
	trial[7] = 650u >> 8;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	trial[5] = trial[6] = trial[7] = trial[9] = 0;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_OK);
	trial[8] = 0;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_BAD_ARG);

	uint8_t store[] = { DL_PATUNE_OP_LEVEL_STORE, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 650u & 255u, 650u >> 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	CHECK(cmd(store, sizeof(store) - 2u) == 1 && out[0] == DL_ST_BAD_ARG);
	claim_ok = false;
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 0);
	claim_ok = true;
	level_state = RADIO_PA_KEYED;
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 0);
	level_state = RADIO_PA_MEASURED;
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_OK && level_writes == 1 && profile.drive[0] == 650);
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 1);
	store[11] = store[5];
	store[12] = store[6];
	store[7] = store[5];
	store[8] = store[6];
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 1);
	store[5] = store[6] = store[7] = store[8] = 0;
	CHECK(cmd(store, sizeof(store)) == 1 && out[0] == DL_ST_OK && level_writes == 2 && profile.drive[0] == 0);

	const uint8_t list[] = { DL_PATUNE_OP_SLOT_LIST };
	slots[1] = (settings_pa_profile_t){ .hz = 146000000u, .drive = { 610 } };
	CHECK(cmd(list, sizeof(list)) == 1u + 20u * SETTINGS_PA_PROFILES && out[0] == DL_ST_OK);
	CHECK(out[1] == 0 && out[21] == (uint8_t)slots[1].hz && out[25] == (uint8_t)610u);
	uint8_t save[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), 0, 0, 0, 0, (uint8_t)650u, 650u >> 8 };
	CHECK(sizeof(save) <= DL_REQ_MAX);
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 2);
	for (unsigned i = 0; i < 4; i++)
		save[6 + i] = (uint8_t)(slots[1].hz >> (8u * i));
	save[26] = (uint8_t)610u;
	save[27] = 610u >> 8;
	save[12] = 1;
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 2);
	save[12] = 0;
	save[24] = 1;
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 2);
	save[24] = 0;
	CHECK(cmd(save, sizeof(save) - 1u) == 1 && out[0] == DL_ST_BAD_ARG);
	channel.tx_hz = hz + 1000;
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 2);
	channel.tx_hz = hz;
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_OK && slots[1].hz == hz && slots[1].drive[0] == 650);
	CHECK(cmd(save, sizeof(save)) == 1 && out[0] == DL_ST_REFUSED && level_writes == 3);
	// Reject below-floor and above-ceiling drives on LEVEL_STORE too.
	uint8_t low_store[] = { DL_PATUNE_OP_LEVEL_STORE, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 499u & 255u, 499u >> 8, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0 };
	CHECK(cmd(low_store, sizeof(low_store)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 3);
	low_store[5] = 800u & 255u;
	low_store[6] = 800u >> 8;
	CHECK(cmd(low_store, sizeof(low_store)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 3);

	// All-factory clear ALWAYS succeeds even when factory calibration levels dip (700, 650, 900);
	// valid tied presets (700, 700, 0) also succeed under non-decreasing ordering.
	level_dip_mode = 1u;
	uint8_t tied_slot[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
	tied_slot[10] = 700u & 255u; tied_slot[11] = 700u >> 8;
	tied_slot[12] = 700u & 255u; tied_slot[13] = 700u >> 8;
	tied_slot[26] = 650u & 255u; tied_slot[27] = 650u >> 8;
	CHECK(cmd(tied_slot, sizeof(tied_slot)) == 1 && out[0] == DL_ST_OK && level_writes == 4);
	// Now clear all overrides back to dipping factory calibration: must succeed.
	uint8_t clear_slot[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
	clear_slot[26] = 700u & 255u; clear_slot[27] = 700u >> 8;
	clear_slot[28] = 700u & 255u; clear_slot[29] = 700u >> 8;
	CHECK(cmd(clear_slot, sizeof(clear_slot)) == 1 && out[0] == DL_ST_OK && level_writes == 5);
	CHECK(slots[1].drive[0] == 0 && slots[1].drive[1] == 0);

	// Dipping factory table nominal 600 / 900 / 800: reject worsening dip (700 after 900) and
	// top drive 900 against nominal top 800; accept monotonic fix and unconditional all-zero restore.
	level_dip_mode = 2u;
	uint8_t dip_trial[10] = { DL_PATUNE_OP_LEVEL_TRIAL, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), 2, 700u & 255u, 700u >> 8, 9, 0 };
	CHECK(cmd(dip_trial, sizeof(dip_trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	dip_trial[6] = 900u & 255u; dip_trial[7] = 900u >> 8;
	CHECK(cmd(dip_trial, sizeof(dip_trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	dip_trial[5] = 1;
	CHECK(cmd(dip_trial, sizeof(dip_trial)) == 1 && out[0] == DL_ST_BAD_ARG);
	// Slot store with worsening dip {0, 0, 700} and top ceiling violation {0, 0, 900} / {0, 750, 900} rejected.
	uint8_t dip_slot[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
	dip_slot[14] = 700u & 255u; dip_slot[15] = 700u >> 8;
	CHECK(cmd(dip_slot, sizeof(dip_slot)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 5);
	dip_slot[14] = 900u & 255u; dip_slot[15] = 900u >> 8;
	CHECK(cmd(dip_slot, sizeof(dip_slot)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 5);
	dip_slot[12] = 750u & 255u; dip_slot[13] = 750u >> 8;
	CHECK(cmd(dip_slot, sizeof(dip_slot)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == 5);
	// Monotonic fix {0, 700, 750} accepted, then all-zero restore unconditionally succeeds.
	dip_slot[12] = 700u & 255u; dip_slot[13] = 700u >> 8;
	dip_slot[14] = 750u & 255u; dip_slot[15] = 750u >> 8;
	CHECK(cmd(dip_slot, sizeof(dip_slot)) == 1 && out[0] == DL_ST_OK && level_writes == 6);
	uint8_t dip_clear[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
	dip_clear[28] = 700u & 255u; dip_clear[29] = 700u >> 8;
	dip_clear[30] = 750u & 255u; dip_clear[31] = 750u >> 8;
	CHECK(cmd(dip_clear, sizeof(dip_clear)) == 1 && out[0] == DL_ST_OK && level_writes == 7);
	CHECK(slots[1].drive[0] == 0 && slots[1].drive[1] == 0 && slots[1].drive[2] == 0);
	// Previously saved non-zero override on an empty-bounds level (level 2 on 600/900/800):
	// LEVEL_INFO still exposes base + saved with 0|0 bounds, single-level clear keeps level 0,
	// and all-zero restore succeeds even when only the empty-bounds level was saved.
	profile.hz = hz;
	profile.drive[0] = 650u;
	profile.drive[1] = 0u;
	profile.drive[2] = 750u;
	CHECK(cmd(info, 1) > 1 && has("level.2=800|0|0|750|High\n"));
	uint8_t partial_clear[] = { DL_PATUNE_OP_LEVEL_STORE, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24),
		650u & 255u, 650u >> 8, 0, 0, 0, 0,
		650u & 255u, 650u >> 8, 0, 0, 750u & 255u, 750u >> 8 };
	CHECK(cmd(partial_clear, sizeof(partial_clear)) == 1 && out[0] == DL_ST_OK && level_writes == 8);
	CHECK(profile.drive[0] == 650u && profile.drive[1] == 0u && profile.drive[2] == 0u);
	profile.drive[0] = 0u;
	profile.drive[2] = 750u;
	uint8_t empty_only_clear[] = { DL_PATUNE_OP_LEVEL_STORE, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24),
		0, 0, 0, 0, 0, 0,
		0, 0, 0, 0, 750u & 255u, 750u >> 8 };
	CHECK(cmd(empty_only_clear, sizeof(empty_only_clear)) == 1 && out[0] == DL_ST_OK && level_writes == 9);
	CHECK(profile.drive[0] == 0u && profile.drive[1] == 0u && profile.drive[2] == 0u);
	slots[1].hz = hz;
	slots[1].drive[0] = 650u;
	slots[1].drive[1] = 0u;
	slots[1].drive[2] = 750u;
	uint8_t slot_partial_clear[42] = { DL_PATUNE_OP_SLOT_STORE, 1, (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24), (uint8_t)hz, (uint8_t)(hz >> 8),
		(uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
	slot_partial_clear[10] = 650u & 255u; slot_partial_clear[11] = 650u >> 8;
	slot_partial_clear[26] = 650u & 255u; slot_partial_clear[27] = 650u >> 8;
	slot_partial_clear[30] = 750u & 255u; slot_partial_clear[31] = 750u >> 8;
	CHECK(cmd(slot_partial_clear, sizeof(slot_partial_clear)) == 1 && out[0] == DL_ST_OK && level_writes == 10);
	CHECK(slots[1].drive[0] == 650u && slots[1].drive[2] == 0u);
	level_dip_mode = 0u;

	// The restore flag: the menu's builds only, and the radio is told only when the write went through
	uint8_t flagged[43];
	memcpy(flagged, save, sizeof(save));
	for (unsigned i = 0; i < 4; i++)
		flagged[6 + i] = (uint8_t)(hz >> (8u * i));
	for (unsigned l = 0; l < SETTINGS_PA_LEVELS; l++) {	// what the slot holds now is what's expected
		flagged[26 + 2 * l] = flagged[10 + 2 * l];
		flagged[27 + 2 * l] = flagged[11 + 2 * l];
	}
	flagged[10] = 660u & 255u;
	flagged[11] = 660u >> 8;
	flagged[42] = 1;
#if CONFIG_PA_LEVEL_MENU
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_OK && restored == 1 && slots[1].drive[0] == 660);
	CHECK(restore_writes == 0);	// LAST alone is a plain write
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_REFUSED && restored == 1);	// stale: nothing restored
	for (unsigned l = 0; l < SETTINGS_PA_LEVELS; l++) {	// now expect what the slot holds
		flagged[26 + 2 * l] = (uint8_t)slots[1].drive[l];
		flagged[27 + 2 * l] = (uint8_t)(slots[1].drive[l] >> 8);
	}
	flagged[10] = 670u & 255u;
	flagged[11] = 670u >> 8;
#else
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && slots[1].drive[0] == 650);
	for (unsigned l = 0; l < SETTINGS_PA_LEVELS; l++) {
		flagged[26 + 2 * l] = (uint8_t)slots[1].drive[l];
		flagged[27 + 2 * l] = (uint8_t)(slots[1].drive[l] >> 8);
	}
	flagged[10] = 670u & 255u;
	flagged[11] = 670u >> 8;
#endif
	// The check (level_check): the write's limits, nothing written, the radio not told
	settings_pa_profile_t before = slots[1];
	unsigned writes = level_writes, told = 0;
#if CONFIG_PA_LEVEL_MENU
	told = restored;
#endif
	CHECK(has_info("patune.level_check=1\n") && has_info("patune.level_restore=1\n"));
	flagged[42] = DL_PATUNE_SLOT_CHECK;
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_OK && level_writes == writes);
	CHECK(memcmp(&before, &slots[1], sizeof before) == 0);
	claim_ok = false;	// a check takes no claim either: the radio may be busy writing
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_OK && level_writes == writes);
	claim_ok = true;
	flagged[12] = 1u;	// a level the board doesn't have: refused as the write would be
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == writes);
	flagged[12] = 0u;
	channel.tx_hz = hz + 1000;	// a split channel: refused as the write would be
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_REFUSED);
	channel.tx_hz = hz;
	// Flags that don't go together, or that this firmware doesn't know
	static const uint8_t bad_flags[] = {
		DL_PATUNE_SLOT_CHECK | DL_PATUNE_SLOT_RESTORE, DL_PATUNE_SLOT_CHECK | DL_PATUNE_SLOT_LAST,
		DL_PATUNE_SLOT_FIRST, DL_PATUNE_SLOT_FIRST | DL_PATUNE_SLOT_LAST, 32u, 0x80u,
	};
	for (unsigned i = 0; i < sizeof bad_flags; i++) {
		flagged[42] = bad_flags[i];
		CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == writes);
	}
	// A restore's writes take the long form (PR #600 review, finding 1): the flags, the restore's token, then the
	// block checksum. RESTORE without a token, or in the short form, is a bad argument
	flagged[42] = DL_PATUNE_SLOT_RESTORE | DL_PATUNE_SLOT_FIRST;
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == writes);
	uint8_t tagged[51];
	memcpy(tagged, flagged, sizeof flagged);
	memset(tagged + 43, 0, 8);
	CHECK(cmd(tagged, sizeof(tagged)) == 1 && out[0] == DL_ST_BAD_ARG && level_writes == writes);	// token 0
	const uint32_t token = 0xA5C30F01u;
	for (unsigned i = 0; i < 4; i++)
		tagged[43 + i] = (uint8_t)(token >> (8u * i));
	// A write of a restore: the first starts the restore's Undo, the last tells the radio
	CHECK(cmd(tagged, sizeof(tagged)) == 1 && out[0] == DL_ST_OK && level_writes == writes + 1);
	CHECK(restore_writes == 1 && restore_flags == SETTINGS_PA_RESTORE_FIRST && restore_token == token &&
	      slots[1].drive[0] == 670);
	tagged[26] = tagged[10];
	tagged[27] = tagged[11];
	tagged[10] = 680u & 255u;
	tagged[11] = 680u >> 8;
	tagged[42] = DL_PATUNE_SLOT_RESTORE;
	CHECK(cmd(tagged, sizeof(tagged)) == 1 && out[0] == DL_ST_OK && restore_writes == 2 && restore_flags == 0u);
	tagged[26] = tagged[10];
	tagged[27] = tagged[11];
	tagged[10] = 690u & 255u;
	tagged[11] = 690u >> 8;
	tagged[42] = DL_PATUNE_SLOT_RESTORE | DL_PATUNE_SLOT_LAST;
	// With RESTORE, LAST stores the restore in every build; the menu's builds also show it
	CHECK(cmd(tagged, sizeof(tagged)) == 1 && out[0] == DL_ST_OK && restore_writes == 3 &&
	      restore_flags == SETTINGS_PA_RESTORE_LAST && slots[1].drive[0] == 690);
	for (unsigned l = 0; l < SETTINGS_PA_LEVELS; l++) {	// flagged expects what the slot holds now
		flagged[26 + 2 * l] = (uint8_t)slots[1].drive[l];
		flagged[27 + 2 * l] = (uint8_t)(slots[1].drive[l] >> 8);
	}
	flagged[10] = 690u & 255u;
	flagged[11] = 690u >> 8;
	// BLOCK (finding 3): the long form with the block's checksum, passed on to the store; not with RESTORE, not in
	// the short form, and no checksum without it
	uint8_t guarded[51];
	memcpy(guarded, flagged, sizeof flagged);
	guarded[42] = DL_PATUNE_SLOT_BLOCK;
	const uint32_t sum = 0xEDAA7931u;
	memset(guarded + 43, 0, 4);
	for (unsigned i = 0; i < 4; i++)
		guarded[47 + i] = (uint8_t)(sum >> (8u * i));
	unsigned plain = level_writes;
	CHECK(cmd(guarded, sizeof(guarded)) == 1 && out[0] == DL_ST_OK && block_writes == 1 && block_sum_sent == sum &&
	      level_writes == plain + 1);
	flagged[42] = DL_PATUNE_SLOT_BLOCK;
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && block_writes == 1);
	guarded[42] = DL_PATUNE_SLOT_BLOCK | DL_PATUNE_SLOT_RESTORE;
	CHECK(cmd(guarded, sizeof(guarded)) == 1 && out[0] == DL_ST_BAD_ARG && block_writes == 1);
	guarded[42] = 0;
	CHECK(cmd(guarded, sizeof(guarded)) == 1 && out[0] == DL_ST_BAD_ARG && block_writes == 1);	// a stray sum
	memset(guarded + 43, 0, 8);
	for (unsigned l = 0; l < SETTINGS_PA_LEVELS; l++) {
		guarded[26 + 2 * l] = (uint8_t)slots[1].drive[l];
		guarded[27 + 2 * l] = (uint8_t)(slots[1].drive[l] >> 8);
	}
	CHECK(cmd(guarded, sizeof(guarded)) == 1 && out[0] == DL_ST_OK && block_writes == 1);	// the long form, plain
	flagged[42] = 0;
#if CONFIG_PA_LEVEL_MENU
	CHECK(restored == told + 1);
#else
	// LAST alone is an older computer's restore that tells the menu: a build without the menu refuses it
	flagged[42] = DL_PATUNE_SLOT_LAST;
	CHECK(cmd(flagged, sizeof(flagged)) == 1 && out[0] == DL_ST_BAD_ARG && restore_writes == 3);
	(void)told;
#endif
}

#if CONFIG_PA_LEVEL_MENU
// While the calibration menu holds the transmitter, trials of another kind are refused (radio.h radio_pa_menu_owns);
// a cancel (step 0) still goes through
static void test_menu_owns(void)
{
	const uint32_t hz = guide_point.hz;
	channel = (channel_t){ .rx_hz = hz, .tx_hz = hz, .mode = RADIO_MODE_FM };
	uint8_t trial[] = { DL_PATUNE_OP_LEVEL_TRIAL, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 0, 650u & 255u, 650u >> 8, 11, 0 };
	menu_owned = true;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_REFUSED);
	trial[6] = trial[7] = 0;
	CHECK(cmd(trial, sizeof(trial)) == 1 && out[0] == DL_ST_OK);
	const pa_tune_guided_t *was = tune.guided;
	tune.guided = &guide;
	uint8_t test[] = { DL_PATUNE_OP_GUIDED_TEST, 0, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 12, 0, 0 };
	trial_step = 0;
	CHECK(cmd(test, sizeof(test)) == 1 && out[0] == DL_ST_REFUSED && trial_step == 0);
	test[6] = 0;
	CHECK(cmd(test, sizeof(test)) == 1 && out[0] == DL_ST_OK);
	menu_owned = false;
	test[6] = 12;
	CHECK(cmd(test, sizeof(test)) == 1 && out[0] == DL_ST_OK && trial_step == 12);
	test[6] = 0;
	CHECK(cmd(test, sizeof(test)) == 1 && out[0] == DL_ST_OK && trial_step == 0);
	// Each arm the link makes ran under the lock that the radio task takes to change the owner
	CHECK(guide_unlocked_arms == 0 && pa_lock_depth == 0);
	tune.guided = was;
}
#endif
#endif

static uint16_t at(size_t i)
{
	return (uint16_t)(out[1 + 2 * i] | (out[2 + 2 * i] << 8));
}

// ROW: band b, row r, n values u16 LE
static size_t row_req(uint8_t b, uint8_t r, const uint16_t *v, size_t n)
{
	uint8_t req[3 + 2 * PA_TUNE_POINTS_MAX] = { DL_PATUNE_OP_ROW, b, r };
	for (size_t i = 0; i < n; i++) {
		req[3 + 2 * i] = (uint8_t)v[i];
		req[4 + 2 * i] = (uint8_t)(v[i] >> 8);
	}
	CHECK(3 + 2 * n <= DL_REQ_MAX);		// what the host tool can send
	return cmd(req, (uint16_t)(3 + 2 * n));
}

static size_t commit_req(uint8_t b)
{
	const uint8_t req[2] = { DL_PATUNE_OP_COMMIT, b };
	return cmd(req, 2);
}

// A SET as the host tool sends it: each row of band b (points values each, from v row-major), then COMMIT. The
// COMMIT's reply
static size_t set_req(uint8_t b, const uint16_t *v, uint8_t points)
{
	for (uint8_t r = 0; r < ROWS; r++) {
		if (row_req(b, r, v + r * points, points) != 1 || out[0] != DL_ST_OK) {
			return 1;
		}
	}
	return commit_req(b);
}

static void test_guided(void)
{
	const uint8_t info_req[] = { DL_PATUNE_OP_INFO };
	const uint8_t get[] = { DL_PATUNE_OP_GUIDED_GET, 0, 0, 0, 0, 0 };
	const uint32_t hz = guide_point.hz;
	uint8_t req[] = { DL_PATUNE_OP_GUIDED_TEST, 0, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16),
		(uint8_t)(hz >> 24), 12, 0, 0, 0, 0, 0 };
	CHECK(cmd(get, sizeof get) == 1 && out[0] == DL_ST_UNAVAILABLE);
	tune.guided = &guide;
	CHECK(cmd(info_req, sizeof info_req) > 1 && has("patune.guided=446000000\n") &&
	      has("patune.guide.0.range=440000000|450000000\n"));
	channel.tx_hz = channel.rx_hz = hz;
	channel.mode = RADIO_MODE_FM;
	CHECK(cmd(req, 9) == 1 && out[0] == DL_ST_OK && trial_step == 12);
	channel.rx_only = true;
	CHECK(cmd(req, 9) == 1 && out[0] == DL_ST_REFUSED && trial_step == 0);
	channel.rx_only = false;
	channel.tx_hz += 12500;
	CHECK(cmd(req, 9) == 1 && out[0] == DL_ST_REFUSED);
	channel.tx_hz = hz;
	req[8] = 2;
	CHECK(cmd(req, 9) == 1 && out[0] == DL_ST_BAD_ARG);
	req[0] = DL_PATUNE_OP_GUIDED_SET;
	req[8] = 50;
	req[10] = 154;
	radio_state = RS_TX;
	CHECK(cmd(req, sizeof req) == 1 && out[0] == DL_ST_REFUSED && saved_hz == 0);
	radio_state = RS_IDLE;
	CHECK(cmd(req, sizeof req) == 1 && out[0] == DL_ST_OK && saved_hz == hz);
	CHECK(cmd(get, sizeof get) == 14 && out[0] == DL_ST_OK && at(2) == 154 && out[7] == 2 &&
	      out[8] == 12 && out[10] == 50 && out[12] == 154);
}
static void fuzz_guided(void)
{
	static const uint8_t seed[][42] = {
		{ DL_PATUNE_OP_GUIDED_GET, 0 },
		{ DL_PATUNE_OP_GUIDED_TEST, 0, 0x80, 0x6b, 0x95, 0x1a, 12 },
		{ DL_PATUNE_OP_GUIDED_SET, 0, 0x80, 0x6b, 0x95, 0x1a, 12, 0, 50, 0, 154 },
		{ DL_PATUNE_OP_SLOT_LIST },
		{ DL_PATUNE_OP_SLOT_STORE, 0, 0x80, 0x6b, 0x95, 0x1a, 0, 0, 0, 0, 0x10, 0x02 },
	};
	static const uint8_t lengths[] = { 6, 9, 12, 1, sizeof seed[0] };
	fuzz_t f;
	fuzz_init(&f, 0x50415455);
	for (long i = 0; i < fuzz_iters(2000); i++) {
		unsigned op = fuzz_below(&f, sizeof lengths / sizeof lengths[0]);
		uint8_t frame[DL_REQ_MAX];
		memcpy(frame, seed[op], lengths[op]);
		int len = fuzz_mutate(&f, frame, lengths[op], sizeof frame);
		if (len != 0) {
			frame[0] = seed[op][0];
		}
		uint8_t *req = fuzz_exact(frame, len);
		size_t n = cmd(req, (uint16_t)len);
		CHECK(n == 1 || (frame[0] == DL_PATUNE_OP_GUIDED_GET && n == 14) ||
		      (frame[0] == DL_PATUNE_OP_SLOT_LIST && n == 1u + 20u * SETTINGS_PA_PROFILES));
		free(req);
	}
}

#endif

int main(void)
{
	const uint8_t op_info[] = { DL_PATUNE_OP_INFO }, op_clear[] = { DL_PATUNE_OP_CLEAR };
#ifdef PATUNE_NONE_BOARD
	const uint8_t get0[] = { DL_PATUNE_OP_GET, 0 };
	CHECK(cmd(op_info, 1) == 1 && out[0] == DL_ST_UNAVAILABLE);
	CHECK(cmd(get0, 2) == 1 && out[0] == DL_ST_UNAVAILABLE);
	CHECK(cmd(op_clear, 1) == 1 && out[0] == DL_ST_UNAVAILABLE);
#else
	memset(own_tab, 0xFF, sizeof own_tab);

	// The description
	ignored_b = true;
	CHECK(cmd(op_info, 1) > 1 && out[0] == DL_ST_OK);
	CHECK(has("patune.unit=drive step\n") && has("patune.rows=2\n") && has("patune.levels=3\n") && has("patune.bands=2\n"));
	CHECK(has("patune.row.0.name=5 W\n") && has("patune.row.1.name=40 W\n"));
	CHECK(has("patune.0.name=UHF\npatune.0.points=3\npatune.0.hz=400000000|410000000|420000000\n"));
	CHECK(has("patune.0.min=28\npatune.0.max=218\npatune.0.ignored=0\n"));
	CHECK(has("patune.1.hz=136000000|145500000\n") && has("patune.1.min=55\n") && has("patune.1.ignored=1\n"));
	CHECK(has("patune.fixed=\n") && !has(".unused="));
	CHECK(has("patune.1.ignored=1\npatune.1.first_min=56\n") && !has("patune.0.first_min"));
	ignored_b = false;
	// The rows no level uses, per band: only from a board with row_used
	tune.row_used = row_used;
	CHECK(cmd(op_info, 1) > 1 && out[0] == DL_ST_OK && has("patune.0.unused=\n") && has("patune.1.unused=0\n"));
	tune.row_used = NULL;
#if CONFIG_PA_LEVEL_GUIDE
	test_levels();
#endif
#if CONFIG_PA_LEVEL_MENU
	test_menu_owns();
#endif
	// The levels the rows don't make: listed by number
	fixed_on = true;
	CHECK(cmd(op_info, 1) > 1 && out[0] == DL_ST_OK && has("patune.fixed=0|2\n"));
#if CONFIG_PA_LEVEL_GUIDE
	CHECK(has("patune.level_step=1\n") && has("patune.level_menu=1\n") == (CONFIG_PA_LEVEL_MENU != 0));
#endif
	fixed_on = false;

	// A band's values: factory, own (none yet), level drives
	const uint8_t get0[] = { DL_PATUNE_OP_GET, 0 }, get1[] = { DL_PATUNE_OP_GET, 1 }, get2[] = { DL_PATUNE_OP_GET, 2 };
	CHECK(cmd(get0, 2) == 1 + 2 * (6 + 6 + 9) && out[0] == DL_ST_OK);
	CHECK(at(0) == 60 && at(2) == 80 && at(3) == 160 && at(5) == 180);
	CHECK(at(6) == PA_TUNE_NONE && at(11) == PA_TUNE_NONE);
	CHECK(at(12) == 1000 && at(14) == 1020 && at(20) == 3020);
	CHECK(cmd(get1, 2) == 1 + 2 * (4 + 4 + 6) && at(0) == 61 && at(3) == 171);
	CHECK(cmd(get2, 2) == 1 && out[0] == DL_ST_BAD_ARG);

	// Store a table: own values where given, the factory's elsewhere
	const uint16_t good[6] = { 50, PA_TUNE_NONE, 70, 150, 160, PA_TUNE_NONE };
	CHECK(set_req(0, good, 3) == 1 && out[0] == DL_ST_OK);
	CHECK(own_tab[0][0][0] == 50 && own_tab[0][0][1] == PA_TUNE_NONE && own_tab[0][1][1] == 160);
	CHECK(cmd(get0, 2) > 1 && at(6) == 50 && at(7) == PA_TUNE_NONE && at(10) == 160);

	// The board's refusals: nothing stored
	const uint16_t range[6] = { 20, 60, 70, 150, 160, 170 };
	CHECK(set_req(0, range, 3) == 1 && out[0] == DL_ST_BAD_ARG && own_tab[0][0][0] == 50);
	const uint16_t order[6] = { 200, 60, 70, 150, 160, 170 };
	CHECK(set_req(0, order, 3) == 1 && out[0] == DL_ST_BAD_ARG && own_tab[0][0][0] == 50);
	store_fails = true;
	CHECK(set_req(0, good, 3) == 1 && out[0] == DL_ST_REFUSED);
	store_fails = false;

	// A wrong length, band or row
	CHECK(row_req(0, 0, good, 2) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(row_req(1, 0, good, 3) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(row_req(2, 0, good, 3) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(row_req(0, ROWS, good, 3) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(commit_req(2) == 1 && out[0] == DL_ST_BAD_ARG);

	// A row missing: nothing stored. Another band's row starts over; a COMMIT uses the held rows once
	const uint16_t other0[6] = { 45, 61, 71, 151, 161, 171 };
	CHECK(row_req(0, 0, other0, 3) == 1 && out[0] == DL_ST_OK);
	CHECK(commit_req(0) == 1 && out[0] == DL_ST_BAD_ARG && own_tab[0][0][0] == 50);
	CHECK(row_req(0, 0, other0, 3) == 1 && row_req(1, 1, other0, 2) == 1 && row_req(0, 1, other0 + 3, 3) == 1);
	CHECK(commit_req(0) == 1 && out[0] == DL_ST_BAD_ARG && own_tab[0][0][0] == 50);
	CHECK(set_req(0, other0, 3) == 1 && out[0] == DL_ST_OK && own_tab[0][0][0] == 45);
	CHECK(commit_req(0) == 1 && out[0] == DL_ST_BAD_ARG);	// the held rows went with the first COMMIT
	CHECK(set_req(0, good, 3) == 1 && out[0] == DL_ST_OK && own_tab[0][0][0] == 50);

	// Never while transmitting
	radio_state = RS_TX;
	const uint16_t other[6] = { 40, 60, 70, 150, 160, 170 };
	CHECK(set_req(0, other, 3) == 1 && out[0] == DL_ST_REFUSED && own_tab[0][0][0] == 50);
	CHECK(cmd(op_clear, 1) == 1 && out[0] == DL_ST_REFUSED && clears == 0);
	CHECK(cmd(get0, 2) > 1 && out[0] == DL_ST_OK);	// reading is fine
	radio_state = RS_IDLE;

	// Back to factory
	CHECK(cmd(op_clear, 1) == 1 && out[0] == DL_ST_OK && clears == 1);
	CHECK(cmd(get0, 2) > 1 && at(6) == PA_TUNE_NONE && at(10) == PA_TUNE_NONE);

	// Unknown ops and lengths
	const uint8_t bad[] = { 9 }, info_long[] = { DL_PATUNE_OP_INFO, 0 };
	CHECK(cmd(bad, 1) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(cmd(info_long, 2) == 1 && out[0] == DL_ST_BAD_ARG);
	CHECK(cmd(get0, 1) == 1 && out[0] == DL_ST_BAD_ARG);
	test_guided();
	fuzz_guided();
#endif
	printf("paTuneDlTest: %s (%d failures)\n", failures ? "FAILED" : "passed", failures);
	return failures ? 1 : 0;
}
