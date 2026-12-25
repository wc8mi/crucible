// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The data flash rewrite test on the debug link (DL_CMD_FLASH_REWRITE, docs/spec/debuglink.md 3.33,
// core/storage/flash_rewrite_test.h): its state as text, the test sector's bytes, and its jobs. No request carries a
// flash address, and a job runs in the housekeeping task, so a reply never waits for the flash writes.
#include "config.h"
#if CONFIG_FLASH_REWRITE_TEST
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_fmt.h"
#include "storage/flash_rewrite_test.h"

static size_t status(uint8_t *out, uint8_t st)
{
	out[0] = st;
	return 1;
}

static const char *const holds_name[FRT_HOLDS_COUNT] = {
	"unreadable", "blank", "cut_run", "waiting", "passed", "failed", "other",
};
static const char *const job_name[FRT_JOB_COUNT] = { "none", "start", "check", "clean", "discard" };
static const char *const refused_name[FRT_REFUSED_COUNT] = {
	"no", "sector", "no_id", "not_saved", "content", "not_restarted", "other_chip",
};
static const char *const result_name[FRT_RESULT_COUNT] = {
	"none", "waiting", "pass", "cleaned", "differs", "neighbor", "error",
};

static size_t text(uint8_t *out, size_t cap)
{
	flash_rewrite_status_t s;
	dl_text_t t;
	flash_rewrite_status(&s);
	out[0] = DL_ST_OK;
	dl_text_init(&t, (char *)out + 1, cap - 1u);
	dl_text(&t, "rewrite.chip=%06lX\nrewrite.running=%s\n", (unsigned long)s.jedec, job_name[s.running]);
	if (s.running == FRT_JOB_NONE) {
		dl_text(&t, "rewrite.sector=0x%06lX\nrewrite.holds=%s\nrewrite.not_ff=%lu\nrewrite.first=",
			(unsigned long)s.sector, holds_name[s.holds], (unsigned long)s.not_ff);
		for (uint8_t i = 0; i < s.shown; i++) {
			dl_text(&t, i != 0u ? "|%03X:%02X" : "%03X:%02X", s.first_at[i], s.first_value[i]);
		}
		dl_text(&t, "\nrewrite.written_at=%lu\n", (unsigned long)s.written_at);
	}
	dl_text(&t, "rewrite.saved=%u\nrewrite.restarted=%u\nrewrite.refused=%s\nrewrite.result=%s\n",
		s.saved ? 1u : 0u, s.restarted ? 1u : 0u, refused_name[s.refused], result_name[s.result]);
	dl_text(&t, "rewrite.round=%u\nrewrite.rounds=%u\nrewrite.writes=%lu\nrewrite.reads=%lu\nrewrite.erases=%lu\n",
		s.round, (unsigned)FLASH_REWRITE_ROUNDS + 1u, (unsigned long)s.writes, (unsigned long)s.reads,
		(unsigned long)s.erases);
	if (s.result == FRT_RESULT_DIFFERS) {
		dl_text(&t, "rewrite.diff_at=%03X\nrewrite.diff_want=%02X\nrewrite.diff_got=%02X\nrewrite.diff_step=%u\n",
			s.diff_at, s.diff_want, s.diff_got, s.diff_step);
	}
	return 1u + t.len;
}

size_t debuglink_cmd_flash_rewrite(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap)
{
	static const flash_rewrite_job_t job[] = { FRT_JOB_START, FRT_JOB_CHECK, FRT_JOB_CLEAN, FRT_JOB_DISCARD };
	uint8_t op = len >= 1u ? req[0] : 0xFFu;
	if (op == DL_FLASH_REWRITE_OP_STATUS && len == 1u) {
		return text(out, cap);
	}
	if (op == DL_FLASH_REWRITE_OP_READ && len == 5u) {
		uint32_t offset = (uint32_t)(req[1] | (req[2] << 8)), n = (uint32_t)(req[3] | (req[4] << 8));
		if (n == 0u || n > DL_FLASH_REWRITE_READ_MAX || n > cap - 1u || offset + n > 4096u) {
			return status(out, DL_ST_BAD_ARG);
		}
		return flash_rewrite_read(offset, out + 1, n) ? status(out, DL_ST_OK) + n : status(out, DL_ST_REFUSED);
	}
	if (op < DL_FLASH_REWRITE_OP_START || op > DL_FLASH_REWRITE_OP_DISCARD ||
	    len != (op == DL_FLASH_REWRITE_OP_START ? 5u : 1u)) {
		return status(out, DL_ST_BAD_ARG);
	}
	uint32_t host_time = op == DL_FLASH_REWRITE_OP_START ?
		(uint32_t)req[1] | ((uint32_t)req[2] << 8) | ((uint32_t)req[3] << 16) | ((uint32_t)req[4] << 24) : 0u;
	return status(out, flash_rewrite_request(job[op - DL_FLASH_REWRITE_OP_START], host_time) ? DL_ST_OK : DL_ST_BUSY);
}
#endif
