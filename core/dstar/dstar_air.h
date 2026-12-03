// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// D-STAR DV on the air interface (Crucible ADR 012, section 2): the profile a session opens with, and the
// stream's geometry in bits. JARL D-STAR specification 4.1 (radio), 6 (DV frames).
//
// D-STAR is binary GMSK at 4800 bit/s: one bit per symbol, dibit 01 (+3) for a 1, 11 (-3) for a 0. A transmission is
// a 64-bit preamble (1010...), a 15-bit frame sync, the 660-bit coded header, then 96-bit voice frames (72 bits of
// voice, 24 of slow data) until a 48-bit end pattern. Every 21st frame (frame 0 of a superframe) carries the 24-bit
// data sync in its slow-data field, 2016 bits apart: the only pattern that recurs, so it is where a receiver joins
// late.
//
// A received copy may be inverted (the discriminator's sense differs between radios and from the sender's), so each
// pattern is listed in both senses; the pattern seen says which.
#ifndef RFOUNDRY_DSTAR_AIR_H
#define RFOUNDRY_DSTAR_AIR_H

#include "hal_air.h"
#include "hal_radio.h"

#define DSTAR_SYM_RATE		4800u
#define DSTAR_PREAMBLE_BITS	64u
#define DSTAR_HDR_SYNC_BITS	15u
#define DSTAR_HDR_AIR_BITS	660u	// the coded header: (328 + 2 tail) x 2
#define DSTAR_VOICE_BITS	72u
#define DSTAR_SLOW_BITS		24u
#define DSTAR_FRAME_BITS	(DSTAR_VOICE_BITS + DSTAR_SLOW_BITS)
#define DSTAR_SUPERFRAME	21u	// frames from one data sync to the next
#define DSTAR_SYNC_EVERY	(DSTAR_FRAME_BITS * DSTAR_SUPERFRAME)	// 2016
#define DSTAR_END_BITS		48u
#define DSTAR_HDR_PATTERN_SYMS	24u	// the header pattern: the preamble's last 9 bits and the frame sync

// air_sync_t.id: the pattern, and the sense it was seen in
enum {
	DSTAR_SID_HDR = 0,	// the preamble's last 9 bits and the 15-bit frame sync: a header follows
	DSTAR_SID_HDR_INV,
	DSTAR_SID_DATA,		// the data sync, in frame 0's slow-data field
	DSTAR_SID_DATA_INV,
};
#define DSTAR_SID_INVERTED(id)	(((id) & 1u) != 0)

// The profile. Gaussian, BT 0.5, +-1200 Hz is the standard's; a chip that transmits its own pulse says so with
// AIR_FIT_SHAPE_APPROX. The header pattern opens its frame (the framer needs a pattern's last symbol inside the frame
// it starts), the coded header follows it; the data sync sits at bit 72 of its frame
#define DSTAR_AIR_PROFILE { \
	.sym_rate = DSTAR_SYM_RATE, \
	.levels = 2, \
	.shape = AIR_SHAPE_GAUSS, \
	.shape_param = 50, \
	.dev_outer_hz = 1200, \
	.timing = AIR_TIMING_CONTINUOUS, \
	.bw = RADIO_BW_12K5, \
	.sync_every_syms = DSTAR_SYNC_EVERY, \
	.sync_any_syms = 0, \
	.idle = 0x77,		/* 1010...: the preamble */ \
	.rx_opts = 0, \
	.nsyncs = 4, \
	.sync = { \
		/* 0101 0101 0 + 111 0110 0101 0000 */ \
		{ .id = DSTAR_SID_HDR, .nsyms = 24, .max_errs = 1, .flags = AIR_SYNC_START_ONLY, .frame_at = 0, \
		  .syms = { 0xDD, 0xDD, 0xD5, 0xD7, 0xDD, 0xFF } }, \
		{ .id = DSTAR_SID_HDR_INV, .nsyms = 24, .max_errs = 1, .flags = AIR_SYNC_START_ONLY, .frame_at = 0, \
		  .syms = { 0x77, 0x77, 0x7F, 0x7D, 0x77, 0x55 } }, \
		/* 1010 1010 1011 0100 0110 1000 */ \
		{ .id = DSTAR_SID_DATA, .nsyms = 24, .max_errs = 1, .flags = AIR_SYNC_PERIODIC, \
		  .frame_at = -(int8_t)DSTAR_VOICE_BITS, .syms = { 0x77, 0x77, 0x75, 0xDF, 0xD7, 0x7F } }, \
		{ .id = DSTAR_SID_DATA_INV, .nsyms = 24, .max_errs = 1, .flags = AIR_SYNC_PERIODIC, \
		  .frame_at = -(int8_t)DSTAR_VOICE_BITS, .syms = { 0xDD, 0xDD, 0xDF, 0x75, 0x7D, 0xD5 } }, \
	}, \
}

#endif
