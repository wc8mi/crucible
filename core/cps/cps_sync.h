// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// The codeplug sync (prototype, design 195 version 5): the session a program runs in sync mode. The host link task
// calls everything here except cps_sync_get (any task). CPS Fast carries the blocks (cps_fast.h, CPSF_OP_SYNC).
#ifndef RFOUNDRY_CPS_SYNC_H
#define RFOUNDRY_CPS_SYNC_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "config.h"

enum {				// CPSF_OP_SYNC's first byte
	CPS_SYNC_REQUEST = 0,	// normal use: restart into sync mode -> reason u8 (CPS_SYNC_WAIT_*), 0: restarting
	CPS_SYNC_STATUS,	// -> mode u8, step u8, error u8, old work u8, then for the codeplug and the list: state u8,
				//    answer u8, number u32, identity
	CPS_SYNC_BEGIN,		// part u8, complete u8, identity -> 0 begun, 1 this sync is finished already
	CPS_SYNC_COMMIT,	// codeplug: CRC-32 u32 of the sectors sent, in bank order. List: up to two of addr u32, len u32,
				// CRC-32 u32 (offsets as in BLOCK)
	CPS_SYNC_LEAVE,		// restart into normal use
};
enum { CPS_SYNC_CODEPLUG = 0, CPS_SYNC_LIST = 1 };
enum { CPS_SYNC_WAIT_NONE = 0, CPS_SYNC_WAIT_TX, CPS_SYNC_WAIT_EMERGENCY, CPS_SYNC_WAIT_AREA };

typedef enum {
	CPS_SYNC_IDLE = 0,	// no part begun
	CPS_SYNC_FILL,		// blocks come
	CPS_SYNC_CHECK,		// the rest is copied and everything compared
	CPS_SYNC_DECIDE,	// the decision is being written: no way back
	CPS_SYNC_DONE,
	CPS_SYNC_FAILED,	// before the decision: the previous codeplug stays
	CPS_SYNC_NOT_KNOWN,	// the decision may have landed: the restart tells
} cps_sync_step_t;

typedef enum {
	CPS_SYNC_E_NONE = 0,
	CPS_SYNC_E_NEWER,	// written by a newer firmware
	CPS_SYNC_E_INCOMPLETE,	// the first sync, or one from "cannot tell", must be complete
	CPS_SYNC_E_FLASH,
	CPS_SYNC_E_CHECK,	// not what was sent, or not a codeplug
	CPS_SYNC_E_LINK,	// the program went quiet
} cps_sync_error_t;

typedef struct {
	uint8_t step, error, part;
	uint8_t sectors;	// of the codeplug, checked in the new bank
	uint32_t blocks;	// of the list
} cps_sync_view_t;

#if CONFIG_CODEPLUG_SYNC
bool cps_sync_open(void);			// a part is being filled: blocks are taken
bool cps_sync_takes(uint32_t addr);		// the block at this flash address belongs to the open part
bool cps_sync_block(uint32_t addr, const uint8_t *data, uint32_t now_ms);
size_t cps_sync_cmd(const uint8_t *a, uint16_t n, uint8_t *out, size_t cap, uint32_t now_ms);
void cps_sync_tick(uint32_t now_ms);
void cps_sync_get(cps_sync_view_t *out);
void cps_sync_leave(void);			// any task: the next tick restarts, unless the decision is being written
#endif
#endif
