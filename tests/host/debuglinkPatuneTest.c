// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// PATUNE from the cable through the debug link's own command switch (core/debuglink/debuglink.c), not only its handler
// (paTuneDlTest.c): the operations that tested and stored calibration from a computer (6, 7, 9, 10, 12) answer "bad
// argument" in every build, the one with no transmit power feature too, where the rest of PATUNE is an unknown command.
// debuglinkPatuneTestOn has CONFIG_PA_TUNE: INFO describes the board there
#include <stdio.h>
#include <string.h>
#define board board_as_declared
#include "board.h"
#undef board
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_frame.h"
#include "hal_pa_tune.h"
#include "hal_time.h"
#include "hostlink/hostlink.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

extern board_t board;

#if CONFIG_PA_TUNE
static const uint32_t hz[2] = { 400000000u, 420000000u };
static const pa_tune_band_t bands[1] = { { "UHF", 2, hz, 28, 218, 0 } };
static const char *const rows[1] = { "5 W" };
static uint16_t factory(uint8_t b, uint8_t r, uint8_t i) { return (uint16_t)(60u + b + r + i); }
static uint16_t own(uint8_t b, uint8_t r, uint8_t i) { (void)b; (void)r; (void)i; return PA_TUNE_NONE; }
static uint16_t level_drive(uint8_t b, uint8_t i, uint8_t l) { return (uint16_t)(100u + b + i + l); }
static bool ignored(uint8_t b) { (void)b; return false; }
static int writes;
static pa_tune_result_t set(uint8_t b, const uint16_t *v) { (void)b; (void)v; writes++; return PA_TUNE_OK; }
static bool clear(void) { writes++; return true; }
static const hal_pa_tune_t tune = {
	.rows = 1, .row_names = rows, .band_count = 1, .bands = bands, .levels = 1, .unit = "drive step",
	.factory = factory, .own = own, .set = set, .clear = clear, .level_drive = level_drive, .ignored = ignored,
};
board_t board = { .name = "test", .pa_tune = &tune };
#else
board_t board = { .name = "test" };
#endif

static const hostlink_side_t *side;
void hostlink_set_side_protocol(const hostlink_side_t *s) { side = s; }
uint32_t hal_millis(void) { return 1234; }

static uint8_t wrote[DL_HDR + DL_REPLY_MAX + 2];
static size_t wrote_len;
size_t hostlink_write(const uint8_t *buf, size_t len)
{
	CHECK(wrote_len + len <= sizeof wrote);
	if (wrote_len + len > sizeof wrote)
		return 0;
	memcpy(wrote + wrote_len, buf, len);
	wrote_len += len;
	return len;
}

// One frame in on the cable; the reply's status, its text in wrote + DL_HDR + 1
static uint8_t ask(const uint8_t *req, uint16_t len)
{
	uint8_t frame[DL_HDR + 16 + 2];
	memcpy(frame + DL_HDR, req, len);
	size_t n = dl_frame(frame, DL_CMD_PATUNE, 7, len);
	memset(wrote, 0, sizeof wrote);
	wrote_len = 0;
	CHECK(side->feed(frame, n, hal_millis()) == n);
	CHECK(wrote_len > DL_HDR + 2u);
	return wrote[DL_HDR];
}

int main(void)
{
	static const uint8_t removed[] = { 6, 7, 9, 10, 12 };

	debuglink_start();
	for (unsigned i = 0; i < sizeof removed; i++) {
		uint8_t req[13] = { removed[i], 0, 0x80, 0x84, 0x95, 0x1A, 0x58, 0x02 };	// with arguments they once took
		for (uint16_t len = 1; len <= sizeof req; len++) {
			CHECK(ask(req, len) == DL_ST_BAD_ARG);
			CHECK(wrote_len == DL_HDR + 1u + 2u);	// the status alone
		}
	}
	const uint8_t info = DL_PATUNE_OP_INFO;
#if CONFIG_PA_TUNE
	CHECK(writes == 0);
	CHECK(ask(&info, 1) == DL_ST_OK && strstr((const char *)wrote + DL_HDR + 1, "rows=1") != NULL);
	CHECK(ask(&info, 0) == DL_ST_BAD_ARG);
#else
	CHECK(ask(&info, 1) == DL_ST_UNKNOWN_CMD);
	CHECK(ask(&info, 0) == DL_ST_UNKNOWN_CMD);
	static const uint8_t other[] = { DL_PATUNE_OP_LEVEL_INFO, DL_PATUNE_OP_SLOT_LIST, 13, 255 };
	for (unsigned i = 0; i < sizeof other; i++)
		CHECK(ask(&other[i], 1) == DL_ST_UNKNOWN_CMD);
#endif
	printf(failures ? "debuglinkPatuneTest: %d FAILED\n" : "debuglinkPatuneTest: all passed\n", failures);
	return failures != 0;
}
