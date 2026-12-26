// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's NXDN mode, one entry of the raw air modes (see hotspotNxdn.h, hotspotAir.h,
// docs/spec/hotspot-nxdn.md)
#include "config.h"
#if CONFIG_HOTSPOT_NXDN	// the whole file
#include <string.h>
#include "hotspot/hotspotNxdn.h"
#include "hotspot/mmdvm.h"
#include "nxdn/nxdn.h"
#include "../../hal/hal_radio.h"

_Static_assert((HOTSPOT_NXDN_RING & (HOTSPOT_NXDN_RING - 1)) == 0 && HOTSPOT_NXDN_RING <= 128,
	       "the ring's free-running byte indexes need a power of two");
_Static_assert(HOTSPOT_NXDN_RING * HOTSPOT_NXDN_FRAME_BYTES <= HOTSPOT_AIR_RING_BYTES, "the ring outgrew the shared one");
_Static_assert(HOTSPOT_NXDN_FRAME_BYTES == NXDN_FRAME_BYTES && NXDN_FRAME_BYTES <= HOTSPOT_AIR_FRAME_MAX,
	       "an MMDVM NXDN frame is one air frame");
_Static_assert(NXDN_PREAMBLE_SYMS <= HOTSPOT_AIR_FRAME_MAX * 4, "the key-up sequence fits the layer's frame buffer");
_Static_assert(HOTSPOT_AIR_CALL_LEN >= 6, "the screen's IDs: five digits");

// The receiver's lock (rx_t.lock). Noise matches the 10-symbol FSW within two errors now and then, so a lock starts
// on the preamble's tail with the FSW (19 symbols), or, for late entry, on an FSW without error that the next frame's
// FSW confirms; either way only with a LICH that opens a voice channel's frame (nxdn_lich_ok)
enum {
	LK_SEARCH,	// no lock
	LK_TRY,		// an FSW from search: its frame held back until the next one's FSW, one frame on
	LK_CALL,	// locked: every frame goes up
};

static uint16_t rx_head(const air_frame_t *f, void *ctx);
static void rx_frame(const air_frame_t *f, void *ctx);
static void rx_lost(void *ctx);

// NXDN48's profile and syncs, the radio's own receiver's (nxdn.h). The hook sees the FSW and the LICH
static const air_mode_t mode = {
	.name = "NXDN MMDVM",
	.profile = {
		NXDN_AIR_PROFILE_4800,
		NXDN_SYNCS,
	},
	.frame_syms = NXDN_FRAME_SYMS,
	.head_syms = NXDN_LICH_SYM + 8,
	.lost_frames = 6,		// as MMDVM: five frames without an FSW still go up, the sixth is NXDN_LOST
	.head = rx_head,
	.rx_frame = rx_frame,
	.rx_lost = rx_lost,
};
const air_mode_t *const hotspot_nxdn_air_mode = &mode;

// The receiver's state, in the shared layer's lent memory (the receive hooks' context): the provider's task
typedef struct {
	volatile uint8_t lock;		// LK_*: LK_CALL is a call being heard
	bool have_held;			// LK_TRY's frame, held back until the lock is confirmed
	int16_t held_rssi;
	uint8_t held[NXDN_FRAME_BYTES];
} rx_t;
_Static_assert(sizeof(rx_t) <= HOTSPOT_AIR_RX_BYTES, "NXDN's receive state outgrew the shared layer's room for it");

static uint32_t rx_unconfirmed, vcall_ok, vcall_bad;
// The screen's last call (host link task only): a first or last frame the host wrote, decoded at the next poll
static bool net_due;
static uint8_t net_buf[NXDN_FRAME_BYTES];

// The last call read, either direction (since boot); serial counts the calls noted, shown is the serial the screen's
// view has
static struct {
	uint16_t src, dst;
	uint8_t ran;
	bool from_net, group;
	uint8_t serial, shown;
} last_call;

// ---- Receive (provider's task) ----

static bool lich_voice(const air_frame_t *f)
{
	return nxdn_lich_ok(f, nxdn_lich_get(f->hard, NULL));
}

// Searching, a lock starts on the preamble's tail with the FSW (3 errors in 19 symbols) or, for late entry, on an
// FSW without error, which only becomes a lock when the next frame, one frame on, has one too (else rx_lost drops it:
// nothing went up, nothing is sent); each with a voice channel's LICH. Locked, every frame goes up, FSW or not, until
// the framer gives up (lost_frames). There is no end to look for: MMDVM leaves that to the host
static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	rx_t *m = ctx;
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0;

	switch (m->lock) {
	case LK_SEARCH:
		if (!sync || !lich_voice(f)) {
			return 0;
		}
		if (f->sync_id == NXDN_SYNC_PREAMBLE) {
			m->lock = LK_CALL;
		} else if (f->sync_errs == 0) {
			m->lock = LK_TRY;
		} else {
			return 0;
		}
		break;
	case LK_TRY:
		if (!sync || f->sync_errs != 0 || !lich_voice(f)) {
			return 0;	// a chance match: rx_lost drops the held frame
		}
		m->lock = LK_CALL;
		break;
	default:
		break;
	}
	return NXDN_FRAME_SYMS;
}

// A whole frame from its FSW: up as NXDN_DATA, its flag 1 when the frame had an FSW (as MMDVM). A late entry's first
// frame waits for the lock to be confirmed and goes up just ahead of the second
static void rx_frame(const air_frame_t *f, void *ctx)
{
	rx_t *m = ctx;
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0;

	if (f->nsyms != NXDN_FRAME_SYMS || f->offset != 0) {
		return;
	}
	if (m->lock == LK_TRY) {
		memcpy(m->held, f->hard, NXDN_FRAME_BYTES);
		m->held_rssi = f->rssi_dbm;
		m->have_held = true;
		return;
	}
	if (m->have_held) {
		m->have_held = false;
		hotspot_air_stats.rx_frames++;
		hotspot_air_up(MMDVM_NXDN_DATA, 1, m->held, m->held_rssi);
	}
	if (!sync) {
		hotspot_air_stats.rx_flywheel++;
	}
	hotspot_air_stats.rx_frames++;
	hotspot_air_up(MMDVM_NXDN_DATA, sync ? 1 : 0, f->hard, f->rssi_dbm);
}

static void rx_lost(void *ctx)
{
	rx_t *m = ctx;
	uint8_t lock = m->lock;

	m->lock = LK_SEARCH;
	m->have_held = false;
	if (lock == LK_TRY) {
		rx_unconfirmed++;	// noise, most likely: nothing went up, so nothing ends for the host
		return;
	}
	hotspot_air_stats.rx_lost++;
	hotspot_air_up(MMDVM_NXDN_LOST, 0, NULL, 0);
}

// ---- The last call, for the screen (host link task) ----

// A call's first and last frames carry SACCH non-superframe (USC 0) and the call's VCALL or TX_REL in a FACCH1: the
// IDs either way, so a late entry's call shows at its end. The LICH alone is cheap and tells them; others are skipped
static bool lich_ns(const uint8_t *frame)
{
	int lich = nxdn_lich_get(frame, NULL);

	return lich >= 0 && NXDN_LICH_RF(lich) == NXDN_RF_RDCH && NXDN_LICH_USC(lich) == NXDN_USC_SACCH_NS &&
	       NXDN_LICH_OPT(lich) != NXDN_STEAL_NONE;
}

// A VCALL alone there: the first frame of a call (a TX_REL is the last one)
static bool is_header(const uint8_t *frame)
{
	return lich_ns(frame) && nxdn_facch1_vcall_peek(frame, NXDN_LICH_OPT(nxdn_lich_get(frame, NULL)) == NXDN_STEAL_SECOND);
}

static void id_text(char *out, uint16_t id)
{
	char t[6];
	uint8_t n = 0;

	do {
		t[n++] = (char)('0' + id % 10);
		id /= 10;
	} while (id != 0);
	for (uint8_t i = 0; i < n; i++) {
		out[i] = t[n - 1 - i];
	}
	out[n] = '\0';
}

// core/nxdn descrambles, deinterleaves, runs the Viterbi decoder and checks the CRCs. Not inlined: the work area is
// on this task's stack only for this call, off the paths that answer the host (the stack check counts it)
static __attribute__((noinline)) void note_frame(const uint8_t *frame, bool from_net)
{
	nxdn_fec_work_t w;
	uint8_t sacch[NXDN_SACCH_BYTES], msg[NXDN_FACCH1_BYTES];
	nxdn_vcall_t v;
	int lich = nxdn_lich_get(frame, NULL);
	uint8_t opt = (uint8_t)NXDN_LICH_OPT(lich);
	// FACCH1 in VCH 1-2 unless only the second half is stolen; with both, the second when the first fails
	bool ok = (opt != NXDN_STEAL_SECOND) && (nxdn_facch1_get(frame, NULL, 0, &w, msg) >= 0) &&
		  nxdn_vcall_parse(msg, &v);

	if (!ok && opt != NXDN_STEAL_FIRST) {
		ok = (nxdn_facch1_get(frame, NULL, 1, &w, msg) >= 0) && nxdn_vcall_parse(msg, &v);
	}
	if (!ok) {
		vcall_bad++;
		return;
	}
	vcall_ok++;
	last_call.src = v.src;
	last_call.dst = v.dst;
	last_call.ran = (nxdn_sacch_get(frame, NULL, &w, sacch) >= 0) ? NXDN_SR_RAN(sacch[0]) : last_call.ran;
	last_call.from_net = from_net;
	last_call.group = (v.call_type == NXDN_CALL_GROUP) || (v.call_type == NXDN_CALL_BROADCAST);
	last_call.serial++;
}

// ---- The entry's hooks (host link task) ----

static void up_frame(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	if ((cmd == MMDVM_NXDN_DATA) && (len > NXDN_FRAME_BYTES) && lich_ns(payload + 1)) {
		note_frame(payload + 1, false);
	}
}

static void net_frame(const uint8_t *f)
{
	if (lich_ns(f)) {
		memcpy(net_buf, f, NXDN_FRAME_BYTES);	// for the screen: decoded at the next poll, not here
		net_due = true;
	}
}

static void poll(void)
{
	if (net_due) {
		net_due = false;
		note_frame(net_buf, true);
	}
}

// The view's last call: the IDs are spelled once per call
static bool view(hotspot_view_t *v)
{
	if (last_call.shown == last_call.serial) {
		return false;
	}
	last_call.shown = last_call.serial;
	v->air_call = true;
	v->air_from_net = last_call.from_net;
	v->air_group = last_call.group;
	v->air_code_name = "RAN";
	v->air_code = last_call.ran;
	id_text(v->air_src, last_call.src);
	id_text(v->air_dst, last_call.dst);
	return true;
}

static bool rx_call(const void *rx)
{
	return ((const rx_t *)rx)->lock == LK_CALL;
}

const hotspot_air_mode_t hotspot_nxdn = {
	.name = "NXDN",
	.air = &mode,
	.mode = MMDVM_MODE_NXDN,
	.mode_bit = MMDVM_MODE_BIT_NXDN,
	.cmds = { MMDVM_NXDN_DATA },
	.cmd_lost = MMDVM_NXDN_LOST,
	.frame_bytes = NXDN_FRAME_BYTES,
	.status_at = 8,			// frame offset 11, inside the base status: the SFR keeps its bytes (hotspot-air.md 3)
	.marker = NULL,			// MMDVMHost uses NXDN on any modem that takes the mode bit
	.fill = 0x5F,			// the reference deviation pattern, as MMDVM's TX delay
	.lead_in_ms = HOTSPOT_NXDN_LEAD_MS,
	.key_up = nxdn_preamble,	// then the preamble's tail ahead of the first FSW (4.4.3), as MMDVM
	.key_up_syms = NXDN_PREAMBLE_SYMS,
	.ring = HOTSPOT_NXDN_RING,
	.prebuffer = HOTSPOT_NXDN_PREBUFFER,
	.prebuffer_ms = HOTSPOT_NXDN_PREBUFFER_MS,
	.hang_frames = HOTSPOT_NXDN_HANG_FRAMES,
	.rx_call = rx_call,
	.is_header = is_header,
	.net_frame = net_frame,
	.up_frame = up_frame,
	.poll = poll,
	.view = view,
};

void hotspot_nxdn_register(void)
{
	rx_unconfirmed = vcall_ok = vcall_bad = 0;
	net_due = false;
	memset(&last_call, 0, sizeof(last_call));
	hotspot_air_register(&hotspot_nxdn);
}

void hotspot_nxdn_init(const hal_air_t *a, hotspot_send_fn send)
{
	hotspot_air_init(a, send);
	hotspot_nxdn_register();
}

void hotspot_nxdn_get_stats(hotspot_nxdn_stats_t *s)
{
	s->rx_unconfirmed = rx_unconfirmed;
	s->vcall_ok = vcall_ok;
	s->vcall_bad = vcall_bad;
}

#endif	// CONFIG_HOTSPOT_NXDN
