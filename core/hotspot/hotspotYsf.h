// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's YSF mode (CONFIG_HOTSPOT_YSF, docs/spec/hotspot-ysf.md): the radio as a System Fusion (C4FM)
// modem for an MMDVM host, one entry of the raw air modes (hotspotAir.h). The host does all the coding: each YSF_DATA
// frame it writes is 120 bytes of on-air bits, the sync first, which go out as 4FSK after a lead-in of the preamble
// pattern, the transmitter off after the host's terminator. What the receiver hears goes up the same way: 960 hard-decided bits from a sync, with a flywheel over three
// frames without one, then YSF_LOST in place of the fourth (as MMDVM). A lock starts on a sync with at most one symbol
// wrong and holds on three, so noise never opens one. No FEC, no voice codec in the radio. Wide deviation, or half of
// it when SET_CONFIG asks (MMDVMHost LowDeviation=1).
//
// For the hotspot screen (hotspot_view_t) the radio decodes the FICH of each frame and, in a header or terminator, the
// call signs of its CSD1, with core/ysf, in the host link task, never in the provider's task. A call joined late shows
// at its terminator.
#ifndef RFOUNDRY_HOTSPOT_YSF_H
#define RFOUNDRY_HOTSPOT_YSF_H

#include <stdbool.h>
#include <stdint.h>
#include "hotspot/hotspotAir.h"

#define HOTSPOT_YSF_FRAME_BYTES		120	// one frame, 960 bits, 100 ms on air
#define HOTSPOT_YSF_RING		8	// frames from the host buffered for the air (a power of two): 800 ms
#define HOTSPOT_YSF_PREBUFFER		2	// a transmission keys up with this many frames buffered (200 ms of jitter) ...
#define HOTSPOT_YSF_PREBUFFER_MS	200	// ... or once its first frame has waited this long
#define HOTSPOT_YSF_LEAD_MS		200	// the preamble pattern at key-up (MMDVM's TX delay before SET_CONFIG sets it)
#define HOTSPOT_YSF_HANG_FRAMES		2	// the ring empty mid-transmission: pattern frames sent this long, then unkeyed

// The table entry (hotspotAir.h)
extern const hotspot_air_mode_t hotspot_ysf;
// After hotspot_air_init: register the entry, the last call cleared
void hotspot_ysf_register(void);
// After hotspot_init() and mmdvm_init(), for a build whose only raw mode is YSF (the host tests): hotspot_air_init
// with the board's provider (NULL: no YSF mode) and the frame output to the host, then hotspot_ysf_register
void hotspot_ysf_init(const hal_air_t *air, hotspot_send_fn send);
static inline bool hotspot_ysf_on(void) { return hotspot_air_on() == &hotspot_ysf; }

// ---- Counters (since boot), for tests and the debug link: YSF's own (the shared layer's are hotspot_air_stats) ----
typedef struct {
	uint32_t head_ok, head_bad;		// headers and terminators read for the screen (either direction): call
						// signs read, not
	bool lodev;				// low deviation asked for (SET_CONFIG): the next session opens with it
} hotspot_ysf_stats_t;
void hotspot_ysf_get_stats(hotspot_ysf_stats_t *s);

// The air modes the hotspot opens with (tests): YSF's wide profile and its sync, and the low deviation one
extern const air_mode_t *const hotspot_ysf_air_mode;
extern const air_mode_t *const hotspot_ysf_air_mode_lo;

#endif
