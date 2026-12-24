// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The debug link's PATUNE command (core/debuglink/debuglink_patune.c, docs/spec/debuglink.md 3.31) against a fake
// board with two bands of two rows: the description text, a band's values, a stored table sent a row at a time and
// committed (every request within DL_REQ_MAX, a row missing refused), the levels the rows don't make, the board's refusals passed on (range, order,
// store), no write while transmitting, back to factory; built again with PATUNE_NONE_BOARD for a board without tuning
// (paTuneDlTestNone).
#include <stdio.h>
#include <string.h>
#define board board_as_declared
#include "board.h"
#undef board
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_frame.h"
#include "hal_time.h"
#include "fuzz.h"
#include "radio/radio.h"
#include "settings/settings.h"

static int failures;
extern board_t board;	// the test changes what it has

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
static uint16_t saved_steps[3];
static uint32_t saved_hz;

static uint16_t guide_get(uint8_t point, uint32_t *hz, uint16_t *values, bool *saved)
{
	CHECK(point == 0);
	if (*hz == 0u) *hz = saved_hz ? saved_hz : guide_point.hz;
	memcpy(values, saved_steps, sizeof saved_steps);
	*saved = *hz == saved_hz;
	return 154u;
}

static const pa_tune_guided_t guide = {
	.count = 1, .points = &guide_point, .get = guide_get,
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

static bool level_free;	// the board leaves every level to the user (hal_radio_t.tx_drive_range)

bool radio_pa_drive_free(uint32_t hz, uint16_t *warn)
{
	(void)hz;
	(void)warn;
	return level_free;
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
void settings_pa_profile(uint32_t hz, settings_pa_profile_t *out)
{
	CHECK(hz == guide_point.hz);
	*out = profile;
}

bool settings_pa_slots(settings_pa_profile_t out[SETTINGS_PA_PROFILES])
{
	memcpy(out, slots, sizeof slots);
	return true;
}

#endif

board_t board = { .name = "test", .pa_tune = &tune,
#if CONFIG_PA_LEVEL_GUIDE
	.radio = &rf, .power_count = 3, .power_names = level_names,
#endif
};
#else
board_t board = { .name = "test" };
#endif

static uint8_t out[1100];

static size_t cmd(const uint8_t *req, uint16_t len)
{
	memset(out, 0, sizeof out);
	return debuglink_cmd_patune(req, len, out, sizeof out);
}

// The calibration a computer had (docs/spec/debuglink.md 3.31): a test (6), a profile written (7), a level tried (9),
// presets stored (10, 12). Each answers a bad argument at every length, whatever this radio supports
static void removed_ops_refused(void)
{
	static const uint8_t removed[] = { 6, 7, 9, 10, 12 };
	for (unsigned i = 0; i < sizeof removed; i++) {
		uint8_t req[43] = { removed[i] };
		for (uint16_t len = 1; len <= sizeof req; len++)
			CHECK(cmd(req, len) == 1 && out[0] == DL_ST_BAD_ARG);
	}
}

#ifndef PATUNE_NONE_BOARD
static bool has(const char *s)
{
	return strstr((const char *)out + 1, s) != NULL;
}

#if CONFIG_PA_LEVEL_GUIDE
// The one flags field docs/spec/debuglink.md 3.31 gives a PATUNE reply is GUIDED_GET's, and LEVEL_INFO's free=1 is
// described with its keys. A flag or a timed test the page names past these fails here
static void test_doc_flags(void)
{
	static char doc[256 * 1024];
	FILE *f = fopen("../../docs/spec/debuglink.md", "rb");
	CHECK(f != NULL);
	if (f == NULL)
		return;
	size_t n = fread(doc, 1, sizeof doc - 1u, f);
	fclose(f);
	doc[n] = '\0';
	char *from = strstr(doc, "### 3.31"), *to = from != NULL ? strstr(from + 1, "\n### ") : NULL;
	CHECK(from != NULL && to != NULL);
	if (from == NULL || to == NULL)
		return;
	*to = '\0';
	static const char *const known[] = {
		"flags u8 (bit 1: profile saved at this frequency; bit 0 is always 0)",
	};
	for (unsigned i = 0; i < sizeof known / sizeof known[0]; i++) {
		char *at = strstr(from, known[i]);
		CHECK(at != NULL);
		if (at != NULL)
			memset(at, ' ', strlen(known[i]));
	}
	// What is left names no other flag or timed value
	for (const char *w = from; (w = strstr(w, "flag")) != NULL; w++) {
		const char *l = w;
		while (l > from && l[-1] != '\n')
			l--;
		printf("FAIL %s:%d: a PATUNE flag the handler doesn't take: %.120s\n", __FILE__, __LINE__, l);
		failures++;
	}
	CHECK(strstr(from, "`timed`") == NULL && strstr(from, "timed u8") == NULL);
	CHECK(strstr(from, "`free=1` where the board leaves every level to the user") != NULL);
}

static void test_levels(void)
{
	const uint32_t hz = guide_point.hz;
	const uint8_t info[] = { DL_PATUNE_OP_LEVEL_INFO, 11 };
	channel = (channel_t){ .rx_hz = hz, .tx_hz = hz, .mode = RADIO_MODE_FM };
	CHECK(cmd(info, 1) > 1 && out[0] == DL_ST_OK);
	CHECK(has("level.0=600|500|799|0|Low\n") && has("alias.1=0\n"));
	CHECK(!has("free=1\n") && !has("pulse_ms") && !has("token") && !has("state"));
	level_free = true;	// LEVEL_INFO says so where the board leaves the levels to the user (debuglink.md 3.31)
	CHECK(cmd(info, 1) > 1 && has("free=1\n"));
	level_free = false;
	CHECK(cmd(info, 1) > 1 && !has("free=1\n"));
	CHECK(cmd(info, 2) == 1 && out[0] == DL_ST_BAD_ARG);	// the byte that kept a trial alive: no trial now

	const uint8_t list[] = { DL_PATUNE_OP_SLOT_LIST };
	slots[1] = (settings_pa_profile_t){ .hz = 146000000u, .drive = { 610 } };
	CHECK(cmd(list, sizeof(list)) == 1u + 20u * SETTINGS_PA_PROFILES && out[0] == DL_ST_OK);
	CHECK(out[1] == 0 && out[21] == (uint8_t)slots[1].hz && out[25] == (uint8_t)610u);

	// A stored drive on a level with empty bounds (level 2 on 600/900/800) is still shown
	level_dip_mode = 2u;
	profile = (settings_pa_profile_t){ .hz = hz, .drive = { 650u, 0u, 750u } };
	CHECK(cmd(info, 1) > 1 && has("level.2=800|0|0|750|High\n"));
	level_dip_mode = 0u;
}

// The removed operations with arguments they took once, a cancel's too: they leave the stored presets alone, whatever the
// menu does. The radio's own menu is the only calibration
static void test_removed_ops(void)
{
	static const uint8_t removed[] = { 6, 7, 9, 10, 12 };
	const uint32_t hz = guide_point.hz;
	channel = (channel_t){ .rx_hz = hz, .tx_hz = hz, .mode = RADIO_MODE_FM };
	settings_pa_profile_t was = profile, had[SETTINGS_PA_PROFILES];
	memcpy(had, slots, sizeof had);
	const pa_tune_guided_t *g = tune.guided;
	tune.guided = &guide;
	for (unsigned i = 0; i < sizeof removed; i++) {
		uint8_t req[43] = { removed[i], 0, (uint8_t)hz, (uint8_t)(hz >> 8), (uint8_t)(hz >> 16), (uint8_t)(hz >> 24) };
		// LEVEL_TRIAL and LEVEL_STORE had the frequency first, SLOT_STORE and the guided ones a slot or point
		if (removed[i] == 9u || removed[i] == 10u) {
			for (unsigned b = 0; b < 4u; b++)
				req[1u + b] = (uint8_t)(hz >> (8u * b));
			req[5] = 0;
		}
		req[8] = 11;
		for (uint16_t len = 1; len <= sizeof req; len++) {
			CHECK(cmd(req, len) == 1 && out[0] == DL_ST_BAD_ARG);
		}
	}
	tune.guided = g;
	CHECK(memcmp(&was, &profile, sizeof was) == 0 && memcmp(had, slots, sizeof had) == 0 && saved_hz == 0);
}

// The same answer on a radio without the factory table, without the levels' drive, and without either. The ops that are
// left answer as before: INFO from what the radio has, unavailable with nothing
static void test_removed_ops_any_radio(void)
{
	const uint8_t op_info[] = { DL_PATUNE_OP_INFO }, get0[] = { DL_PATUNE_OP_GET, 0 },
		      levels[] = { DL_PATUNE_OP_LEVEL_INFO }, list[] = { DL_PATUNE_OP_SLOT_LIST };
	const hal_radio_t *radio = board.radio;
	for (int without = 0; without < 4; without++) {
		board.pa_tune = without & 1 ? NULL : &tune;
		board.radio = without & 2 ? NULL : radio;
		removed_ops_refused();
		if (without == 3)
			CHECK(cmd(op_info, 1) == 1 && out[0] == DL_ST_UNAVAILABLE);
		else
			CHECK(cmd(op_info, 1) > 1 && out[0] == DL_ST_OK && has("patune.level_guide=1\n") == !(without & 2) &&
			      has("patune.rows=2\n") == !(without & 1));
		CHECK(cmd(get0, 2) >= 1 && out[0] == (without & 1 ? DL_ST_UNAVAILABLE : DL_ST_OK));
		CHECK(cmd(levels, 1) >= 1 && out[0] == (without & 2 ? DL_ST_UNAVAILABLE : DL_ST_OK));
		CHECK(cmd(list, 1) >= 1 && out[0] == (without & 2 ? DL_ST_UNAVAILABLE : DL_ST_OK));
	}
	board.pa_tune = &tune;
	board.radio = radio;
}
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
	CHECK(cmd(get, sizeof get) == 1 && out[0] == DL_ST_UNAVAILABLE);
	tune.guided = &guide;
	CHECK(cmd(info_req, sizeof info_req) > 1 && has("patune.guided=446000000\n") &&
	      has("patune.guide.0.range=440000000|450000000\n") && !has("bench"));
	CHECK(cmd(get, sizeof get) == 14 && out[0] == DL_ST_OK && out[7] == 0);
	// A profile an older firmware stored is still shown
	saved_hz = hz;
	saved_steps[0] = 12;
	saved_steps[1] = 50;
	saved_steps[2] = 154;
	CHECK(cmd(get, sizeof get) == 14 && out[0] == DL_ST_OK && at(2) == 154 && out[7] == 2 &&
	      out[8] == 12 && out[10] == 50 && out[12] == 154);
}

static void fuzz_guided(void)
{
	static const uint8_t seed[][42] = {
		{ DL_PATUNE_OP_GUIDED_GET, 0 },
		{ 6, 0, 0x80, 0x6b, 0x95, 0x1a, 12 },
		{ 7, 0, 0x80, 0x6b, 0x95, 0x1a, 12, 0, 50, 0, 154 },
		{ DL_PATUNE_OP_SLOT_LIST },
		{ 12, 0, 0x80, 0x6b, 0x95, 0x1a, 0, 0, 0, 0, 0x10, 0x02 },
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
	removed_ops_refused();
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
	test_doc_flags();
	test_levels();
	test_removed_ops();
	test_removed_ops_any_radio();
#endif
	// The levels the rows don't make: listed by number
	fixed_on = true;
	CHECK(cmd(op_info, 1) > 1 && out[0] == DL_ST_OK && has("patune.fixed=0|2\n"));
#if CONFIG_PA_LEVEL_GUIDE
	CHECK(has("patune.level_guide=1\n") && has("patune.level_slots=1\n"));
	CHECK(has("patune.level_menu=1\n") == (CONFIG_PA_LEVEL_MENU != 0));
	CHECK(!has("patune.level_step") && !has("patune.menu_only"));	// what the computer's calibration asked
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
