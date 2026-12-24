// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Henri Lavikainen OH6HL
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's M17 mode, one entry of the raw air modes (see hotspotM17.h, hotspotAir.h,
// docs/spec/hotspot-m17.md)
#include "config.h"
#if CONFIG_HOTSPOT_M17	// the whole file
#include <string.h>
#include "hotspot/hotspotM17.h"
#include "hotspot/mmdvm.h"
#include "m17/m17.h"
#include "m17/m17_call.h"	// M17_AIR_PROFILE_PHY: the physical layer M17 channels use
#include "../../hal/hal_radio.h"

_Static_assert((HOTSPOT_M17_RING & (HOTSPOT_M17_RING - 1)) == 0 && HOTSPOT_M17_RING <= 128,
	       "the ring's free-running byte indexes need a power of two");
_Static_assert(HOTSPOT_M17_RING * HOTSPOT_M17_FRAME_BYTES <= HOTSPOT_AIR_RING_BYTES, "the ring outgrew the shared one");
_Static_assert(HOTSPOT_M17_FRAME_BYTES == M17_FRAME_BYTES && MMDVM_M17_FRAME_LEN == M17_FRAME_BYTES &&
	       M17_FRAME_BYTES <= HOTSPOT_AIR_FRAME_MAX, "an MMDVM M17 frame is one air frame");
_Static_assert(HOTSPOT_AIR_CALL_LEN >= M17_CALL_TEXT, "the screen's call signs are core/m17's");

enum { SYNC_STREAM, SYNC_LSF, SYNC_PACKET, SYNC_EOT };

// The receiver's lock (rx_t.lock). Noise on an idle channel matches an 8-symbol pattern often (all four are outer
// symbols only, as clipped noise is), so a lock starts only on the 16-symbol preamble and LSF pattern, or, for late
// entry, on a stream sync that the next frame's stream sync confirms; the packet pattern counts only behind an LSF
enum {
	LK_SEARCH,	// no lock
	LK_TRY,		// a stream sync from search: its frame held back until the next one's stream sync, one frame on
	LK_LSF,		// locked behind an LSF: stream and packet frames
	LK_STREAM,	// locked by a confirmed late entry: stream frames
};

static uint16_t rx_head(const air_frame_t *f, void *ctx);
static void rx_frame(const air_frame_t *f, void *ctx);
static void rx_lost(void *ctx);

// M17's profile with every sync burst a transmission carries. The LSF burst counts only behind the preamble's last
// eight symbols (an LSF always follows a preamble; eight symbols alone turn up in payload and noise). The hook takes
// what the framer locks to: syncs are all the radio checks, the host decodes the frames
static const air_mode_t mode = {
	.name = "M17 MMDVM",
	.profile = {
		M17_AIR_PROFILE_PHY,
		.nsyncs = 4,
		.sync = {
			{ .id = SYNC_STREAM, .nsyms = 8, .max_errs = 1, .flags = AIR_SYNC_PERIODIC, .frame_at = 0,
			  .syms = { 0xFF, 0x5D } },
			{ .id = SYNC_LSF, .nsyms = 16, .max_errs = 2, .flags = AIR_SYNC_START_ONLY, .frame_at = 8,
			  .syms = { M17_PREAMBLE_BYTE, M17_PREAMBLE_BYTE, 0x55, 0xF7 } },
			{ .id = SYNC_PACKET, .nsyms = 8, .max_errs = 1, .flags = AIR_SYNC_PERIODIC, .frame_at = 0,
			  .syms = { 0x75, 0xFF } },
			{ .id = SYNC_EOT, .nsyms = 8, .max_errs = 1, .flags = AIR_SYNC_PERIODIC, .frame_at = 0,
			  .syms = { 0x55, 0x5D } },
		},
	},
	.frame_syms = M17_FRAME_SYMS,
	.head_syms = M17_SYNC_SYMS,	// the sync burst is all the hook looks at
	.lost_frames = 3,		// two frames without a sync still go up, the third time is M17_LOST
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};
const air_mode_t *const hotspot_m17_air_mode = &mode;

// The receiver's state, in the shared layer's lent memory (the receive hooks' context): the provider's task
typedef struct {
	volatile uint8_t lock;		// LK_*: LK_LSF and LK_STREAM are a call being heard
	bool eot;			// the loss is an EoT burst
	uint8_t last_cmd;		// command of the last frame sent up
	bool have_held;			// LK_TRY's frame, held back until the lock is confirmed
	int16_t held_rssi;
	uint8_t held[M17_FRAME_BYTES];
} rx_t;
_Static_assert(sizeof(rx_t) <= HOTSPOT_AIR_RX_BYTES, "M17's receive state outgrew the shared layer's room for it");

static uint32_t rx_unconfirmed, lsf_ok, lsf_bad;
// The screen's last call (host link task only): an LSF the host wrote, decoded at the next poll; the RF call going up
// has had its LSF decoded (until its EoT or loss)
static bool net_lsf_due, rf_noted;
static uint8_t net_lsf[M17_FRAME_BYTES];

// The last call whose LSF was decoded, either direction (since boot); serial counts the calls noted, shown is the
// serial the screen's view has
static struct {
	uint64_t src, dst;
	uint8_t can;
	bool from_net;
	uint8_t serial, shown;
} last_call;

static bool is_sync(const uint8_t *f, uint16_t sync)
{
	return f[0] == (uint8_t)(sync >> 8) && f[1] == (uint8_t)sync;
}

static bool is_preamble(const uint8_t *f)
{
	return f[0] == M17_PREAMBLE_BYTE && f[1] == M17_PREAMBLE_BYTE;
}

// ---- Receive (provider's task) ----

// Searching, a lock starts on the LSF pattern (one symbol off allowed in its sixteen, eight of them the preamble's)
// or, for late entry, on a stream sync without error, which only becomes a lock when the next frame, one frame on,
// has a stream sync without error too (else rx_lost drops it: nothing went up, nothing is sent). The packet and EoT
// patterns never start one: a packet transmission starts with an LSF. Locked, every frame goes up, sync or not, until
// the framer gives up (lost_frames) or the EoT burst comes where the next sync is due
static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	rx_t *m = ctx;
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0;

	switch (m->lock) {
	case LK_SEARCH:
		if (sync && f->sync_id == SYNC_LSF && f->sync_errs <= 1) {
			m->lock = LK_LSF;
		} else if (sync && f->sync_id == SYNC_STREAM && f->sync_errs == 0) {
			m->lock = LK_TRY;
		} else {
			return 0;
		}
		break;
	case LK_TRY:
		if (!sync || f->sync_id != SYNC_STREAM || f->sync_errs != 0) {
			return 0;	// a chance match: rx_lost drops the held frame
		}
		m->lock = LK_STREAM;
		break;
	default:
		if (sync && f->sync_id == SYNC_EOT) {
			m->eot = true;	// the framer drops the lock: rx_lost sends M17_EOT, not M17_LOST
			return 0;
		}
		break;
	}
	return M17_FRAME_SYMS;
}

// A whole frame from its sync: up by the sync burst that started it. One without a sync keeps the last command, but
// after an LSF it is taken for a stream frame (what follows an LSF in voice, the common case). A packet sync outside
// a call that began with an LSF counts as no sync. A late entry's first frame waits for the lock to be confirmed and
// goes up just ahead of the second
static void rx_frame(const air_frame_t *f, void *ctx)
{
	rx_t *m = ctx;
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0 && !(f->sync_id == SYNC_PACKET && m->lock != LK_LSF);
	uint8_t cmd;

	if (f->nsyms != M17_FRAME_SYMS || f->offset != 0) {
		return;
	}
	if (m->lock == LK_TRY) {
		memcpy(m->held, f->hard, M17_FRAME_BYTES);
		m->held_rssi = f->rssi_dbm;
		m->have_held = true;
		return;
	}
	if (m->have_held) {
		m->have_held = false;
		m->last_cmd = MMDVM_M17_STREAM;
		hotspot_air_stats.rx_frames++;
		hotspot_air_up(MMDVM_M17_STREAM, 1, m->held, m->held_rssi);
	}
	if (!sync) {
		// (0: none yet since the session opened, a stream frame)
		cmd = (m->last_cmd == MMDVM_M17_LINK_SETUP || m->last_cmd == 0) ? MMDVM_M17_STREAM : m->last_cmd;
		hotspot_air_stats.rx_flywheel++;
	} else if (f->sync_id == SYNC_LSF) {
		cmd = MMDVM_M17_LINK_SETUP;
	} else if (f->sync_id == SYNC_PACKET) {
		cmd = MMDVM_M17_PACKET;
	} else {
		cmd = MMDVM_M17_STREAM;
	}
	m->last_cmd = cmd;
	hotspot_air_stats.rx_frames++;
	hotspot_air_up(cmd, sync ? 1 : 0, f->hard, f->rssi_dbm);
}

static void rx_lost(void *ctx)
{
	rx_t *m = ctx;
	bool eot = m->eot;
	uint8_t lock = m->lock;

	m->eot = false;
	m->lock = LK_SEARCH;
	m->have_held = false;
	m->last_cmd = MMDVM_M17_STREAM;
	if (lock == LK_TRY) {
		rx_unconfirmed++;	// noise, most likely: nothing went up, so nothing ends for the host
		return;
	}
	if (eot) {
		hotspot_air_stats.rx_eot++;
	} else {
		hotspot_air_stats.rx_lost++;
	}
	hotspot_air_up(eot ? MMDVM_M17_EOT : MMDVM_M17_LOST, 0, NULL, 0);
}

// ---- The last call, for the screen (host link task) ----

// A frame from its LSF sync word to the last call: core/m17 derandomizes, deinterleaves, runs the Viterbi decoder and
// checks the CRC. Once per call, in the host link task. Not inlined: the work area (1 KB) is on this task's stack only
// for this call, off the paths that answer the host (the stack check counts it)
static __attribute__((noinline)) void note_lsf(const uint8_t *frame, bool from_net)
{
	m17_fec_work_t w;
	uint8_t b[M17_LSF_BYTES];

	if (m17_lsf_get(frame, NULL, &w, b) < 0) {
		lsf_bad++;
		return;
	}
	lsf_ok++;
	last_call.src = m17_addr_get(b + M17_LSF_SRC);
	last_call.dst = m17_addr_get(b + M17_LSF_DST);
	last_call.can = m17_type_can((uint16_t)((b[M17_LSF_TYPE] << 8) | b[M17_LSF_TYPE + 1]));
	last_call.from_net = from_net;
	last_call.serial++;
}

// ---- The entry's hooks (host link task) ----

// An RF call's LSF (45 with a sync) is decoded after it has gone up, once per call
static void up_frame(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	if ((cmd == MMDVM_M17_LINK_SETUP) && (len > M17_FRAME_BYTES) && (payload[0] != 0) && !rf_noted) {
		rf_noted = true;
		note_lsf(payload + 1, false);
	} else if ((cmd == MMDVM_M17_EOT) || (cmd == MMDVM_M17_LOST)) {
		rf_noted = false;
	}
}

static void net_frame(const uint8_t *f)
{
	if (is_sync(f, M17_SYNC_LSF)) {
		memcpy(net_lsf, f, M17_FRAME_BYTES);	// for the screen: decoded at the next poll, not here
		net_lsf_due = true;
	}
}

static void session_end(void)
{
	rf_noted = false;
}

static void poll(void)
{
	if (net_lsf_due) {
		net_lsf_due = false;
		note_lsf(net_lsf, true);
	}
}

// The view's last call: the call signs are spelled once per call
static bool view(hotspot_view_t *v)
{
	if (last_call.shown == last_call.serial) {
		return false;
	}
	last_call.shown = last_call.serial;
	v->air_call = true;
	v->air_from_net = last_call.from_net;
	v->air_group = false;		// call signs: no talkgroup
	v->air_code_name = "CAN";
	v->air_code = last_call.can;
	m17_addr_decode(last_call.src, v->air_src);
	m17_addr_decode(last_call.dst, v->air_dst);
	return true;
}

static bool needs_fill(const uint8_t *f)
{
	return is_sync(f, M17_SYNC_LSF);	// receivers find an LSF behind the preamble
}

static bool is_end(const uint8_t *f)
{
	return is_sync(f, M17_EOT);
}

static bool rx_call(const void *rx)
{
	return ((const rx_t *)rx)->lock >= LK_LSF;
}

const hotspot_air_mode_t hotspot_m17 = {
	.name = "M17",
	.air = &mode,
	.mode = MMDVM_MODE_M17,
	.mode_bit = MMDVM_MODE_BIT_M17,
	.cmds = { MMDVM_M17_LINK_SETUP, MMDVM_M17_STREAM, MMDVM_M17_PACKET, MMDVM_M17_EOT },
	.cmd_lost = MMDVM_M17_LOST,
	.frame_bytes = M17_FRAME_BYTES,
	.status_at = 10,		// frame offset 13 (hotspot-m17.md 3)
	// The text an M17-capable host looks for in a protocol 1 description before it uses M17 (hotspot-m17.md 2): a
	// version marker of the reference hotspot firmware, not ours. Without it the host turns M17 off
	.marker = " M17 v1.6.0",
	.fill = M17_PREAMBLE_BYTE,
	.lead_in_ms = HOTSPOT_M17_PREAMBLE_MS,
	.ring = HOTSPOT_M17_RING,
	.prebuffer = HOTSPOT_M17_PREBUFFER,
	.prebuffer_ms = HOTSPOT_M17_PREBUFFER_MS,
	.hang_frames = HOTSPOT_M17_HANG_FRAMES,
	.needs_fill = needs_fill,
	.is_fill = is_preamble,
	.is_end = is_end,
	.is_header = needs_fill,	// an LSF
	.rx_call = rx_call,
	.net_frame = net_frame,
	.up_frame = up_frame,
	.session_end = session_end,
	.poll = poll,
	.view = view,
};

void hotspot_m17_register(void)
{
	rx_unconfirmed = lsf_ok = lsf_bad = 0;
	net_lsf_due = rf_noted = false;
	memset(&last_call, 0, sizeof(last_call));
	hotspot_air_register(&hotspot_m17);
}

void hotspot_m17_init(const hal_air_t *a, hotspot_send_fn send)
{
	hotspot_air_init(a, send);
	hotspot_m17_register();
}

void hotspot_m17_get_stats(hotspot_m17_stats_t *s)
{
	hotspot_air_get_stats(&s->air);
	s->rx_unconfirmed = rx_unconfirmed;
	s->lsf_ok = lsf_ok;
	s->lsf_bad = lsf_bad;
}

#endif	// CONFIG_HOTSPOT_M17
