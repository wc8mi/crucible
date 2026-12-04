// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's NXDN mode (CONFIG_HOTSPOT_NXDN, docs/spec/hotspot-nxdn.md): the radio as an NXDN modem for an
// MMDVM host, one entry of the raw air modes (hotspotAir.h). NXDN48 only, the rate MMDVM speaks (4800 bit/s, 2400
// symbols/s). The host does all the coding: each NXDN_DATA frame it writes is 48 bytes of on-air bits, FSW first and
// scrambled, which go out as 4FSK after a lead-in and the preamble. What the receiver hears goes up the same way: 384
// hard-decided bits from an FSW, with a flywheel over five frames without one, then NXDN_LOST (as MMDVM). A lock starts on the
// preamble with its FSW, or on an FSW confirmed by the next one (late entry), each with a LICH whose parity holds,
// never on noise's chance 10-symbol match alone. No FEC, no voice codec in the radio.
//
// For the hotspot screen (hotspot_view_t) the radio decodes one thing: each call's VCALL, in the two FACCH1 of the
// call's first frame (LICH SACCH non-superframe, both halves stolen), and the RAN of its SACCH, with core/nxdn, in the
// host link task, never in the provider's task. A call whose first frame was missed (late entry) leaves the last call
// as it was.
#ifndef RFOUNDRY_HOTSPOT_NXDN_H
#define RFOUNDRY_HOTSPOT_NXDN_H

#include <stdbool.h>
#include <stdint.h>
#include "hotspot/hotspotAir.h"

#define HOTSPOT_NXDN_FRAME_BYTES	48	// one NXDN48 frame, 384 bits, 80 ms on air
#define HOTSPOT_NXDN_RING		16	// frames from the host buffered for the air (a power of two): 1.28 s
#define HOTSPOT_NXDN_PREBUFFER		3	// a transmission keys up with this many frames buffered (240 ms of jitter) ...
#define HOTSPOT_NXDN_PREBUFFER_MS	200	// ... or once its first frame has waited this long
#define HOTSPOT_NXDN_LEAD_MS		200	// the reference pattern at key-up, before the preamble (as the radio's NXDN)
#define HOTSPOT_NXDN_HANG_FRAMES	3	// the ring empty mid-transmission: pattern frames sent this long, then unkeyed

// The table entry (hotspotAir.h)
extern const hotspot_air_mode_t hotspot_nxdn;
// After hotspot_air_init: register the entry, the last call cleared
void hotspot_nxdn_register(void);
// After hotspot_init() and mmdvm_init(), for a build whose only raw mode is NXDN (the host tests): hotspot_air_init
// with the board's provider (NULL: no NXDN mode) and the frame output to the host, then hotspot_nxdn_register
void hotspot_nxdn_init(const hal_air_t *air, hotspot_send_fn send);
static inline bool hotspot_nxdn_on(void) { return hotspot_air_on() == &hotspot_nxdn; }

// ---- Counters (since boot), for tests and the debug link: NXDN's own (the shared layer's are hotspot_air_stats) ----
typedef struct {
	uint32_t rx_unconfirmed;		// late-entry locks on an FSW the next frame didn't confirm (dropped)
	uint32_t vcall_ok, vcall_bad;		// first frames decoded for the screen (either direction): VCALL read, not
} hotspot_nxdn_stats_t;
void hotspot_nxdn_get_stats(hotspot_nxdn_stats_t *s);

// The air mode the hotspot receives with (tests): NXDN48's profile with the FSW and preamble syncs
extern const air_mode_t *const hotspot_nxdn_air_mode;

#endif
