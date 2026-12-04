// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Henri Lavikainen OH6HL
// The MMDVM hotspot's M17 mode (CONFIG_HOTSPOT_M17, docs/spec/hotspot-m17.md): the radio as an M17 modem for an
// M17-capable MMDVM host. The host does all the coding: each frame it writes (M17_LINK_SETUP, M17_STREAM, M17_PACKET,
// M17_EOT) is 48 bytes of on-air bits, sync word first, which go out as 4FSK symbols after a short preamble. What the
// receiver hears goes up the same way: 384 hard-decided bits from a sync word, sent by the sync word's type, with a
// flywheel over two missed syncs, then M17_LOST; an EoT sync sends M17_EOT. A lock starts on the LSF pattern behind
// the preamble, or on a stream sync confirmed by the next one (late entry), never on noise's chance 8-symbol match
// alone. No FEC, no voice codec in the radio.
//
// It runs on the board's air interface provider (hal_air.h) through an air session (core/air), with M17's physical
// layer from core/m17 (m17_air_mode's profile) and its own sync list and hooks. While it holds the radio the DMR
// modem is stopped (hotspot.c's hotspot_dmr_release) and hotspot.c's simplex engine stays idle; the radio core keeps
// the hotspot's keying armed as for DMR, and the provider keys inside it. Registered with hotspot.c as its M17 mode;
// mmdvm.c says when it should hold the radio (hotspot_m17_want) and passes it the M17 commands.
//
// Contexts: everything here is called from the host link task, except the air mode's hooks and the transmit feed,
// which run in the provider's task (air_session.h). The transmit ring (host link task -> provider's task) and the
// uplink queue (provider's task -> host link task) have one producer and one consumer each.
//
// For the hotspot screen (hotspot_view_t) the radio decodes one thing: each call's LSF, once, with core/m17
// (m17_lsf_decode: Viterbi and CRC), in the host link task's poll, never in the provider's task. An RF call's LSF as it
// goes up (45 with a sync), a network call's LSF from the host (45) at the next poll. That gives the last call's call
// signs and its CAN (the host never sends its CAN to the modem). A call whose LSF was missed (late entry) leaves the
// last call as it was.
#ifndef RFOUNDRY_HOTSPOT_M17_H
#define RFOUNDRY_HOTSPOT_M17_H

#include <stdbool.h>
#include <stdint.h>
#include "air/air_session.h"
#include "hotspot/hotspot.h"

#define HOTSPOT_M17_FRAME_BYTES	48	// one M17 frame, 384 bits, 40 ms on air
#define HOTSPOT_M17_RING	16	// frames from the host buffered for the air (a power of two): 640 ms
#define HOTSPOT_M17_SPACE_MARGIN 2	// frames the host may have written while our status was on its way
#define HOTSPOT_M17_PREBUFFER	5	// a transmission keys up with this many frames buffered (200 ms of jitter) ...
#define HOTSPOT_M17_PREBUFFER_MS 160	// ... or once its first frame has waited this long, or on an EoT frame
#define HOTSPOT_M17_PREAMBLE_MS	40	// preamble at key-up: one frame of +3 -3 (the M17 specification's minimum)
#define HOTSPOT_M17_HANG_FRAMES	5	// the ring empty mid-transmission: preamble frames sent this long, then unkeyed

// After hotspot_init() and mmdvm_init(): the board's provider (NULL: no M17 mode) and the frame output to the host
void hotspot_m17_init(const hal_air_t *air, hotspot_send_fn send);
// The provider can receive and transmit M17's profile: the version marker and SET_CONFIG's M17 bit count only then
bool hotspot_m17_available(void);

// mmdvm.c: M17 should hold the radio (M17 enabled without DMR, or both and the host in state M17). Taken over, or
// given back once a transmission has ended, in hotspot_poll()
void hotspot_m17_want(bool on);
// M17 holds the radio now (the DMR modem is stopped)
bool hotspot_m17_on(void);
// Pass what is heard up to the host (false: the POCSAG state, received but not passed up)
void hotspot_m17_set_uplink(bool on);

// A frame from the host (M17_LINK_SETUP, M17_STREAM, M17_PACKET, M17_EOT: its 48 bytes after the reserved byte),
// queued for the air. 0 if taken, else the MMDVM NAK reason (MMDVM_NAK_FULL)
uint8_t hotspot_m17_net_frame(const uint8_t *frame, uint32_t now_ms);
// SET_MODE idle while M17 runs: nothing new goes out, a transmission ends after the frame on air, the rest is dropped
void hotspot_m17_net_idle(void);

// ---- Status for GET_STATUS ----
uint8_t hotspot_m17_space(void);	// frames the host may still write (the free ring less the margin)
bool hotspot_m17_transmitting(void);	// from the first buffered frame until the transmission has left the air
bool hotspot_m17_carrier(void);		// receiving: locked to an M17 transmission (a late entry once confirmed)
bool hotspot_m17_rx_overflow(void);	// sticky until read: a received frame was lost (uplink queue full)
bool hotspot_m17_tx_overflow(void);	// sticky until read: a host frame was refused for lack of space

// ---- Counters (since boot), for tests and the debug link ----
typedef struct {
	uint32_t net_frames, net_refused;	// host frames queued; refused (NAK 5)
	uint32_t tx_keyups, tx_frames;		// transmissions started; host frames sent on air
	uint32_t tx_fill;			// preamble frames sent because the ring ran dry mid-transmission
	uint32_t tx_preambles;			// preamble frames put ahead of an LSF mid-transmission
	uint32_t rx_frames, rx_flywheel;	// frames sent up; of those, without a sync (payload byte 0 = 00)
	uint32_t rx_eot, rx_lost;		// M17_EOT and M17_LOST sent up
	uint32_t rx_dropped;			// received frames lost: the uplink queue was full
	uint32_t rx_unconfirmed;		// late-entry locks on a stream sync the next frame didn't confirm (dropped)
	uint32_t opens, open_fails;		// air sessions opened; refused by the provider
	uint32_t takes, gives;			// the radio taken from the DMR modem, given back
	uint32_t lsf_ok, lsf_bad;		// LSFs decoded for the screen (either direction): CRC good, CRC failed
} hotspot_m17_stats_t;
void hotspot_m17_get_stats(hotspot_m17_stats_t *s);

// The air mode the hotspot receives with (tests): M17's profile with the LSF, stream, packet and EoT syncs
extern const air_mode_t *const hotspot_m17_air_mode;

#endif
