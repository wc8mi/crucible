// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Henri Lavikainen OH6HL
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's M17 mode (CONFIG_HOTSPOT_M17, docs/spec/hotspot-m17.md): the radio as an M17 modem for an
// M17-capable MMDVM host, one entry of the raw air modes (hotspotAir.h). The host does all the coding: each frame it
// writes (M17_LINK_SETUP, M17_STREAM, M17_PACKET, M17_EOT) is 48 bytes of on-air bits, sync word first, which go out
// as 4FSK symbols after a short preamble. What the receiver hears goes up the same way: 384 hard-decided bits from a
// sync word, sent by the sync word's type, with a flywheel over two missed syncs, then M17_LOST; an EoT sync sends
// M17_EOT. A lock starts on the LSF pattern behind the preamble, or on a stream sync confirmed by the next one (late
// entry), never on noise's chance 8-symbol match alone. No FEC, no voice codec in the radio.
//
// It runs with M17's physical layer from core/m17 (M17_AIR_PROFILE_PHY) and its own sync list and hooks.
//
// For the hotspot screen (hotspot_view_t) the radio decodes one thing: each call's LSF, once, with core/m17
// (m17_lsf_get: Viterbi and CRC), in the host link task's poll, never in the provider's task. An RF call's LSF as it
// goes up (45 with a sync), a network call's LSF from the host (45) at the next poll. That gives the last call's call
// signs and its CAN (the host never sends its CAN to the modem). A call whose LSF was missed (late entry) leaves the
// last call as it was.
#ifndef RFOUNDRY_HOTSPOT_M17_H
#define RFOUNDRY_HOTSPOT_M17_H

#include <stdbool.h>
#include <stdint.h>
#include "hotspot/hotspotAir.h"

#define HOTSPOT_M17_FRAME_BYTES	48	// one M17 frame, 384 bits, 40 ms on air
#define HOTSPOT_M17_RING	16	// frames from the host buffered for the air (a power of two): 640 ms
#define HOTSPOT_M17_PREBUFFER	5	// a transmission keys up with this many frames buffered (200 ms of jitter) ...
#define HOTSPOT_M17_PREBUFFER_MS 160	// ... or once its first frame has waited this long, or on an EoT frame
#define HOTSPOT_M17_PREAMBLE_MS	40	// preamble at key-up: one frame of +3 -3 (the M17 specification's minimum)
#define HOTSPOT_M17_HANG_FRAMES	5	// the ring empty mid-transmission: preamble frames sent this long, then unkeyed

// The table entry (hotspotAir.h)
extern const hotspot_air_mode_t hotspot_m17;
// After hotspot_air_init: register the entry, the last call cleared
void hotspot_m17_register(void);

// After hotspot_init() and mmdvm_init(), for a build whose only raw mode is M17 (the host tests): hotspot_air_init
// with the board's provider (NULL: no M17 mode) and the frame output to the host, then hotspot_m17_register
void hotspot_m17_init(const hal_air_t *air, hotspot_send_fn send);
static inline bool hotspot_m17_available(void) { return hotspot_air_available(&hotspot_m17); }
static inline bool hotspot_m17_on(void) { return hotspot_air_on() == &hotspot_m17; }
static inline bool hotspot_m17_carrier(void) { return hotspot_m17_on() && hotspot_air_carrier(); }

// ---- Counters (since boot), for tests and the debug link: the shared layer's and M17's own ----
typedef struct {
	hotspot_air_stats_t air;		// the shared layer's (every raw mode)
	uint32_t rx_unconfirmed;		// late-entry locks on a stream sync the next frame didn't confirm (dropped)
	uint32_t lsf_ok, lsf_bad;		// LSFs decoded for the screen (either direction): CRC good, CRC failed
} hotspot_m17_stats_t;
void hotspot_m17_get_stats(hotspot_m17_stats_t *s);

// The air mode the hotspot receives with (tests): M17's profile with the LSF, stream, packet and EoT syncs
extern const air_mode_t *const hotspot_m17_air_mode;

#endif
