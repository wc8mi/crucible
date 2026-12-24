// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// Sync mode's screen, keys and power switch (sync_mode.h). The host link task runs the session (cps/cps_sync.c)
#include "app/sync_mode.h"

#if CONFIG_CODEPLUG_SYNC

#include <string.h>
#include "board.h"
#include "hal_crash.h"
#include "hal_time.h"
#include "codeplug/cp_bank.h"
#include "cps/cps_sync.h"
#include "crash/crash.h"
#include "ui/gfx.h"
#include "ui/i18n.h"
#include "ui/ui_screens.h"
#include "ui/fmt.h"

#define POLL_MS		20u
#define PRESSES		2u	// equal scans that make a press

static bool on, asks;

bool sync_mode_start(void)
{
	return crash_reset()->why == CRASH_WHY_SYNC;
}

bool sync_mode_enter(void)
{
	asks = !sync_mode_start() && cp_bank() == CP_BANK_UNKNOWN && crash_reset()->why != CRASH_WHY_BUILTIN;
	on = asks || sync_mode_start();
	return on;
}

bool sync_mode(void)
{
	return on;
}

bool sync_mode_asks(void)
{
	return asks;
}

static bool unknown(const cps_sync_view_t *v)
{
	return v->step == CPS_SYNC_IDLE && cp_bank_record.state == DECISION_UNKNOWN;
}

static tr_id_t error_text(uint8_t error)
{
	switch (error) {
	case CPS_SYNC_E_NEWER:
		return TRN(SYNC_BODY_NEWER, "Newer firmware wrote the codeplug. Update the firmware first.");
	case CPS_SYNC_E_INCOMPLETE:
		return TRN(SYNC_BODY_INCOMPLETE, "This radio needs the complete codeplug the first time. Read the radio, then "
			   "sync all of it.");
	case CPS_SYNC_E_FLASH:
		return TRN(SYNC_BODY_FLASH, "The radio's memory could not be written. The previous codeplug is still in use.");
	case CPS_SYNC_E_CHECK:
		return TRN(SYNC_BODY_CHECK, "The codeplug did not arrive correctly. The previous codeplug is still in use.");
	default:
		return TRN(SYNC_BODY_LINK, "The connection was lost. The previous codeplug is still in use.");
	}
}

static void draw(const cps_sync_view_t *v)
{
	char text[128];
	sbuf_t b;
	const char *hint = TR(SYNC_HINT_CANCEL, "Back Cancel");

	sb_init(&b, text, sizeof(text));
	if (unknown(v)) {
		sb_str(&b, TR(SYNC_BODY_CANNOT_TELL, "The radio cannot tell which codeplug is current. Sync again, or press OK "
			      "to use the built-in channels until power off."));
		hint = TR(SYNC_HINT_BUILTIN, "OK Built-in");
	} else if (v->step == CPS_SYNC_IDLE && cp_bank_record.state == DECISION_NEWER) {
		sb_str(&b, tr(error_text(CPS_SYNC_E_NEWER)));
		hint = TR(SYNC_HINT_BUILTIN, "OK Built-in");
	} else if (v->step == CPS_SYNC_FAILED) {
		sb_str(&b, v->part == CPS_SYNC_LIST ?
		       TR(SYNC_BODY_LIST, "The caller ID list is incomplete and not in use. Sync it again.") :
		       tr(error_text(v->error)));
		hint = TR(SYNC_HINT_RESTART, "Back Restart");
	} else if (v->step == CPS_SYNC_DONE) {
		sb_str(&b, TR(SYNC_BODY_DONE, "Finished. The radio restarts."));
		hint = "";
	} else if (v->step >= CPS_SYNC_DECIDE) {
		sb_str(&b, TR(SYNC_BODY_SAVING, "Saving. Keep the radio on."));
		hint = "";
	} else if (v->step == CPS_SYNC_CHECK) {
		sb_str(&b, TR(SYNC_BODY_CHECKING, "Checking"));
	} else if (v->step == CPS_SYNC_IDLE) {
		sb_str(&b, TR(SYNC_BODY_WAITING, "Waiting for the program"));
	} else if (v->part == CPS_SYNC_LIST) {
		sb_str(&b, TR(SYNC_BODY_LIST_BLOCKS, "Caller ID list, blocks: "));
		sb_u32(&b, v->blocks, 1);
	} else {
		sb_str(&b, TR(SYNC_BODY_CODEPLUG_PARTS, "Codeplug, parts: "));
		sb_u32(&b, v->sectors, 1);
	}
	gfx_frame_begin();
	ui_draw_message(TR(SYNC_TITLE, "Codeplug sync"), text, hint);
	gfx_flush();
}

// The key pressed since the last call, by its short action: OK or Back
static uint8_t key(void)
{
	static uint32_t last = UINT32_MAX;
	static uint8_t same;
	uint32_t now = board.input->scan();

	if (now != last) {
		last = now;
		same = 0;
		return ACT_NONE;
	}
	if (same > PRESSES || ++same != PRESSES) {
		return ACT_NONE;
	}
	for (unsigned i = 0; i < board.keymap_len; i++) {
		uint8_t a = board.keymap[i].short_action;
		if ((now & (1uL << board.keymap[i].bit)) != 0 && (a == ACT_SELECT || a == ACT_SELECT_AB || a == ACT_BACK)) {
			return a;
		}
	}
	return ACT_NONE;
}

void sync_mode_run(void)
{
	cps_sync_view_t v, shown;

	memset(&shown, 0xFF, sizeof(shown));
	for (;;) {
		memset(&v, 0, sizeof(v));
		cps_sync_get(&v);
		if (memcmp(&v, &shown, sizeof(v)) != 0) {
			shown = v;
			draw(&v);
		}
		uint8_t k = key();
		if ((k == ACT_SELECT || k == ACT_SELECT_AB) && v.step == CPS_SYNC_IDLE && cp_bank() == CP_BANK_UNKNOWN) {
			(void)crash_reboot(board.system, HAL_REBOOT_NORMAL, CRASH_WHY_BUILTIN);
		} else if (k == ACT_BACK && !unknown(&v)) {
			cps_sync_leave();
		}
		if (!board.power->switch_on() && v.step != CPS_SYNC_DECIDE) {
			board.power->latch(false);
		}
		hal_delay_ms(POLL_MS);
	}
}

#endif
