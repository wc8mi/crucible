// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 Henri Lavikainen OH6HL
// The MMDVM hotspot's M17 mode (see hotspotM17.h, docs/spec/hotspot-m17.md)
#include "config.h"
#if CONFIG_HOTSPOT_M17	// the whole file
#include <string.h>
#include "hotspot/hotspotM17.h"
#include "hotspot/mmdvm.h"
#include "m17/m17.h"
#include "m17/m17_call.h"	// M17_AIR_PROFILE_PHY: the physical layer M17 channels use
#include "../../hal/hal_radio.h"

#define UPQ		4	// received frames waiting for the host link task (160 ms of air; it polls every 5 ms)
#define OPEN_RETRY_MS	200	// the provider refused a session: asked again this often
#define UP_PAYLOAD	(1 + HOTSPOT_M17_FRAME_BYTES + 2)	// sync flag, the frame, the RSSI

_Static_assert((HOTSPOT_M17_RING & (HOTSPOT_M17_RING - 1)) == 0 && HOTSPOT_M17_RING <= 128,
	       "the ring's free-running byte indexes need a power of two");
_Static_assert(HOTSPOT_M17_FRAME_BYTES == M17_FRAME_BYTES && MMDVM_M17_FRAME_LEN == M17_FRAME_BYTES,
	       "an MMDVM M17 frame is one air frame");
_Static_assert(HOTSPOT_M17_CALL_LEN == M17_CALL_TEXT, "the screen's call signs are core/m17's");

enum { SYNC_STREAM, SYNC_LSF, SYNC_PACKET, SYNC_EOT };

// The receiver's lock (mem_t.lock). Noise on an idle channel matches an 8-symbol pattern often (all four are outer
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

typedef struct {
	uint8_t cmd;			// MMDVM_M17_*
	uint8_t len;			// payload bytes
	uint8_t payload[UP_PAYLOAD];
} up_t;

// Everything that is the mode's only while it holds the radio: in the simplex engine's data list memory
// (hotspot_dmr_release), so the mode costs no RAM of its own beyond a few words
typedef struct {
	air_session_t s;
	uint8_t frame[M17_FRAME_BYTES];				// the framer's frame buffer (hard decisions only)
	uint8_t ring[HOTSPOT_M17_RING][M17_FRAME_BYTES];	// host frames for the air
	up_t up[UPQ];						// received frames for the host
	volatile uint8_t ring_in, ring_out;			// free running: host link task / the feed
	volatile uint8_t up_in, up_out;				// free running: provider's task / host link task
	// Transmit: the owner's task while priming, then the provider's
	uint8_t tx[M17_FRAME_BYTES];
	uint16_t tx_pos;		// next symbol of tx; M17_FRAME_SYMS: a new frame is due
	uint8_t idle_run;		// preamble frames in a row because the ring was empty
	bool prev_pre, prev_eot;	// the frame queued last was a preamble, an EoT
	volatile bool flush;		// drop the ring and end at the next frame boundary
	// Receive: the provider's task
	volatile uint8_t lock;		// LK_*: LK_LSF and LK_STREAM are a call being heard
	bool eot;			// the loss is an EoT burst
	uint8_t last_cmd;		// command of the last frame sent up
	bool have_held;			// LK_TRY's frame, held back until the lock is confirmed
	int16_t held_rssi;
	uint8_t held[M17_FRAME_BYTES];
	// The screen's last call (host link task only): an LSF the host wrote, decoded at the next poll; the RF call going
	// up has had its LSF decoded (until its EoT or loss)
	bool net_lsf_due, rf_noted;
	uint8_t net_lsf[M17_FRAME_BYTES];
} mem_t;
_Static_assert(sizeof(mem_t) <= HOTSPOT_DMR_LEND_BYTES, "the M17 mode no longer fits the simplex engine's data list");

static const hal_air_t *air;
static hotspot_send_fn send_up;
static mem_t *mem;			// while it holds the radio (and mine says it is set up for this hold)
static bool mine;
static bool want, open;
static volatile bool uplink_on = true;
static volatile bool rx_overflow;
static bool tx_overflow;
static uint32_t first_ms;		// the first frame of a transmission to come was queued
static uint32_t open_ms, now_cache;
static bool open_tried;
static hotspot_m17_stats_t stats;

// The last call whose LSF was decoded, either direction (since boot); serial counts the calls noted, shown is the
// serial the screen's view has
static struct {
	uint64_t src, dst;
	uint8_t can;
	bool from_net;
	uint8_t serial, shown;
} last_call;

static uint8_t ring_count(const mem_t *m)
{
	return (uint8_t)(m->ring_in - m->ring_out);
}

static bool is_sync(const uint8_t *f, uint16_t sync)
{
	return f[0] == (uint8_t)(sync >> 8) && f[1] == (uint8_t)sync;
}

static bool is_preamble(const uint8_t *f)
{
	return f[0] == M17_PREAMBLE_BYTE && f[1] == M17_PREAMBLE_BYTE;
}

// mem is valid only while hotspot.c says the radio is held: hotspot_stop gives it back behind our back
static mem_t *held(void)
{
	if (!hotspot_dmr_held()) {
		mine = false;
		open = false;
		mem = NULL;
	}
	return mine ? mem : NULL;
}

// ---- Receive (provider's task) ----

static void up_push(mem_t *m, uint8_t cmd, uint8_t flag, const uint8_t *frame, int16_t rssi_dbm)
{
	uint8_t in = m->up_in;
	uint8_t raw;

	if (!uplink_on) {
		return;
	}
	if ((uint8_t)(in - m->up_out) >= UPQ) {
		rx_overflow = true;
		stats.rx_dropped++;
		return;
	}
	up_t *u = &m->up[in % UPQ];

	u->cmd = cmd;
	u->len = 0;
	if (frame != NULL) {
		u->payload[0] = flag;
		memcpy(u->payload + 1, frame, M17_FRAME_BYTES);
		u->len = 1 + M17_FRAME_BYTES;
		if (hotspot_rssi_byte(rssi_dbm, &raw)) {
			u->payload[u->len++] = 0;	// the RSSI after the frame, big endian (as after a DMR burst)
			u->payload[u->len++] = raw;
		}
	}
	__sync_synchronize();	// the entry is complete before the index says so
	m->up_in = (uint8_t)(in + 1);
}

// Searching, a lock starts on the LSF pattern (one symbol off allowed in its sixteen, eight of them the preamble's)
// or, for late entry, on a stream sync without error, which only becomes a lock when the next frame, one frame on,
// has a stream sync without error too (else rx_lost drops it: nothing went up, nothing is sent). The packet and EoT
// patterns never start one: a packet transmission starts with an LSF. Locked, every frame goes up, sync or not, until
// the framer gives up (lost_frames) or the EoT burst comes where the next sync is due
static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	mem_t *m = ctx;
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
	mem_t *m = ctx;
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
		stats.rx_frames++;
		up_push(m, MMDVM_M17_STREAM, 1, m->held, m->held_rssi);
	}
	if (!sync) {
		cmd = (m->last_cmd == MMDVM_M17_LINK_SETUP) ? MMDVM_M17_STREAM : m->last_cmd;
		stats.rx_flywheel++;
	} else if (f->sync_id == SYNC_LSF) {
		cmd = MMDVM_M17_LINK_SETUP;
	} else if (f->sync_id == SYNC_PACKET) {
		cmd = MMDVM_M17_PACKET;
	} else {
		cmd = MMDVM_M17_STREAM;
	}
	m->last_cmd = cmd;
	stats.rx_frames++;
	up_push(m, cmd, sync ? 1 : 0, f->hard, f->rssi_dbm);
}

static void rx_lost(void *ctx)
{
	mem_t *m = ctx;
	bool eot = m->eot;
	uint8_t lock = m->lock;

	m->eot = false;
	m->lock = LK_SEARCH;
	m->have_held = false;
	m->last_cmd = MMDVM_M17_STREAM;
	if (lock == LK_TRY) {
		stats.rx_unconfirmed++;	// noise, most likely: nothing went up, so nothing ends for the host
		return;
	}
	if (eot) {
		stats.rx_eot++;
	} else {
		stats.rx_lost++;
	}
	up_push(m, eot ? MMDVM_M17_EOT : MMDVM_M17_LOST, 0, NULL, 0);
}

// ---- Transmit ----

// The provider's queue has room (air_session.h): the host's frames as they are, back to back. Two things are the
// radio's own: a preamble frame ahead of an LSF that doesn't follow one (a call behind another without unkeying;
// receivers find an LSF behind the preamble), and, with the ring empty mid-transmission, preamble frames for as long
// as the air can spare, up to HOTSPOT_M17_HANG_FRAMES, before the transmission ends (a late network frame doesn't
// unkey it). The EoT frame with nothing behind it ends the transmission at once
static void tx_fill(void *ctx)
{
	mem_t *m = ctx;
	uint16_t lead = (uint16_t)(((uint32_t)air->tx_lead_ms * mode.profile.sym_rate) / 1000u + air->tx_chunk_syms);

	for (;;) {
		if (m->tx_pos >= M17_FRAME_SYMS) {
			if (m->flush) {
				m->ring_out = m->ring_in;
				m->flush = false;
				air_session_tx_finish(&m->s);
				return;
			}
			if (ring_count(m) > 0) {
				const uint8_t *f = m->ring[m->ring_out % HOTSPOT_M17_RING];

				if (is_sync(f, M17_SYNC_LSF) && !m->prev_pre) {
					memset(m->tx, M17_PREAMBLE_BYTE, sizeof(m->tx));
					m->prev_pre = true;
					stats.tx_preambles++;
				} else {
					memcpy(m->tx, f, sizeof(m->tx));
					__sync_synchronize();	// copied before the slot is the host's again
					m->ring_out++;
					m->prev_pre = is_preamble(f);
					m->prev_eot = is_sync(f, M17_EOT);
					m->idle_run = 0;
					stats.tx_frames++;
				}
			} else if (m->prev_eot) {
				air_session_tx_finish(&m->s);
				return;
			} else if (air_session_tx_state(&m->s) == AIR_TX_PRIMING || air_session_tx_queued(&m->s) >= lead) {
				return;		// the next frame may still come in time
			} else if (m->idle_run >= HOTSPOT_M17_HANG_FRAMES) {
				air_session_tx_finish(&m->s);
				return;
			} else {
				memset(m->tx, M17_PREAMBLE_BYTE, sizeof(m->tx));
				m->prev_pre = true;
				m->idle_run++;
				stats.tx_fill++;
			}
			m->tx_pos = 0;
		}
		uint16_t n = air_session_tx_space(&m->s);

		if (n == 0) {
			return;
		}
		if (n > M17_FRAME_SYMS - m->tx_pos) {
			n = (uint16_t)(M17_FRAME_SYMS - m->tx_pos);
		}
		if (!air_session_tx(&m->s, m->tx, m->tx_pos, n)) {
			return;
		}
		m->tx_pos = (uint16_t)(m->tx_pos + n);
	}
}

static const air_session_ops_t session_ops = { .tx_fill = tx_fill, .tx_done = NULL };

static bool ring_has_eot(const mem_t *m)
{
	for (uint8_t i = m->ring_out; i != m->ring_in; i++) {
		if (is_sync(m->ring[i % HOTSPOT_M17_RING], M17_EOT)) {
			return true;
		}
	}
	return false;
}

// Owner's task, every poll: the end of a transmission, the start of the next. A transmission keys up once enough is
// buffered to ride out the network's jitter: HOTSPOT_M17_PREBUFFER frames, its EoT, or HOTSPOT_M17_PREBUFFER_MS
static void tx_service(mem_t *m, uint32_t now_ms)
{
	air_tx_state_t st = air_session_tx_state(&m->s);

	if (st == AIR_TX_DONE) {
		air_session_tx_clear(&m->s);	// the radio core keeps the hotspot's keying armed: nothing to switch off
		st = AIR_TX_IDLE;
		first_ms = now_ms;		// frames already behind it wait their prebuffer again
	}
	if (st != AIR_TX_IDLE) {
		return;
	}
	if (m->flush) {
		m->ring_out = m->ring_in;	// nothing feeds from the ring now
		m->flush = false;
	}
	uint8_t n = ring_count(m);

	if (n == 0 || ((n < HOTSPOT_M17_PREBUFFER) && !ring_has_eot(m) && ((now_ms - first_ms) < HOTSPOT_M17_PREBUFFER_MS))) {
		return;
	}
	m->tx_pos = M17_FRAME_SYMS;
	m->idle_run = 0;
	m->prev_pre = true;		// the key-up preamble
	m->prev_eot = false;
	m->flush = false;
	air_session_tx_lead_in(&m->s, M17_PREAMBLE_BYTE, HOTSPOT_M17_PREAMBLE_MS);
	if (!air_session_tx_prime(&m->s)) {
		if (air_session_tx_state(&m->s) == AIR_TX_IDLE) {
			m->ring_out = m->ring_in;	// the provider can't transmit this profile: nothing will go out
		} else {
			air_session_tx_abort(&m->s);	// AIR_TX_DONE follows
		}
		return;
	}
	stats.tx_keyups++;
	air_session_tx_go(&m->s);	// (false: AIR_TX_DONE already, cleared on the next poll)
}

// ---- Holding the radio ----

static mem_t *take(void)
{
	mem_t *m = held();

	if (m != NULL) {
		return m;
	}
	if (!want || air == NULL) {
		return NULL;
	}
	void *p = hotspot_dmr_release();

	if (p == NULL) {
		return NULL;
	}
	mem = p;
	memset(mem, 0, sizeof(*mem));
	mem->last_cmd = MMDVM_M17_STREAM;
	mine = true;
	open = false;
	open_tried = false;
	stats.takes++;
	return mem;
}

static void session_open(mem_t *m, uint32_t now_ms)
{
	if (open || (open_tried && ((now_ms - open_ms) < OPEN_RETRY_MS))) {
		return;
	}
	m->lock = LK_SEARCH;
	m->have_held = false;
	m->eot = false;
	m->last_cmd = MMDVM_M17_STREAM;
	m->up_in = m->up_out = 0;
	if (air_session_open(&m->s, air, &mode, m, m->frame, NULL, M17_FRAME_SYMS, &session_ops, m)) {
		open = true;
		open_tried = false;
		stats.opens++;
	} else {
		open_tried = true;
		open_ms = now_ms;
		stats.open_fails++;
	}
}

// The session closes; a call being heard ends for the host here (M17_LOST), and nothing heard before goes up after
static void session_close(mem_t *m)
{
	if (!open) {
		return;
	}
	bool call = m->lock >= LK_LSF;

	air_session_close(&m->s);
	open = false;
	m->up_out = m->up_in;
	m->rf_noted = false;
	if (call && uplink_on) {
		send_up(MMDVM_M17_LOST, NULL, 0);
		stats.rx_lost++;
	}
	m->lock = LK_SEARCH;
	m->have_held = false;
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
		stats.lsf_bad++;
		return;
	}
	stats.lsf_ok++;
	last_call.src = m17_addr_get(b + M17_LSF_SRC);
	last_call.dst = m17_addr_get(b + M17_LSF_DST);
	last_call.can = m17_type_can((uint16_t)((b[M17_LSF_TYPE] << 8) | b[M17_LSF_TYPE + 1]));
	last_call.from_net = from_net;
	last_call.serial++;
}

// The frames heard go up; an RF call's LSF (45 with a sync) is decoded after it has gone, once per call
static void up_drain(mem_t *m)
{
	while (m->up_out != m->up_in) {
		__sync_synchronize();
		const up_t *u = &m->up[m->up_out % UPQ];

		send_up(u->cmd, u->payload, u->len);
		if ((u->cmd == MMDVM_M17_LINK_SETUP) && (u->len > M17_FRAME_BYTES) && (u->payload[0] != 0) && !m->rf_noted) {
			m->rf_noted = true;
			note_lsf(u->payload + 1, false);
		} else if ((u->cmd == MMDVM_M17_EOT) || (u->cmd == MMDVM_M17_LOST)) {
			m->rf_noted = false;
		}
		m->up_out = (uint8_t)(m->up_out + 1);
	}
}

// Back to DMR once nothing is left to send
static void give(mem_t *m, uint32_t now_ms)
{
	if (open && (ring_count(m) > 0 || air_session_tx_state(&m->s) != AIR_TX_IDLE)) {
		m->flush = true;	// SET_MODE idle has come: what is on air ends after its frame
		tx_service(m, now_ms);
		return;
	}
	session_close(m);
	hotspot_dmr_resume();
	if (!hotspot_dmr_held()) {
		mine = false;
		mem = NULL;
		stats.gives++;
	}
}

static void poll(uint32_t now_ms)
{
	mem_t *m = held();

	now_cache = now_ms;
	if (m != NULL && open) {
		up_drain(m);
	}
	if (m != NULL && m->net_lsf_due) {
		m->net_lsf_due = false;
		note_lsf(m->net_lsf, true);
	}
	if (!want || !hotspot_running()) {
		if (m != NULL) {
			give(m, now_ms);
		}
		return;
	}
	m = take();
	if (m == NULL) {
		return;		// DMR still sending: asked again on the next poll
	}
	session_open(m, now_ms);
	if (open) {
		tx_service(m, now_ms);
	}
}

// ---- hotspot.c's other mode ----

static bool alt_active(void)
{
	return held() != NULL;
}

static void alt_event(uint8_t kind, const dmr_burst_t *burst, uint32_t now_ms)
{
	(void)kind;
	(void)burst;
	(void)now_ms;		// the DMR modem is stopped: what it queued before is dropped
}

static uint8_t alt_net_frame(uint8_t command, uint8_t control, const uint8_t *frame, uint32_t now_ms)
{
	(void)command;
	(void)control;
	(void)frame;
	(void)now_ms;
	return MMDVM_NAK_WRONG_MODE;	// DMR frames while M17 holds the radio
}

// The screen's view while M17 holds the radio: receiving is the receiver locked to an M17 transmission, not the DMR
// side's carrier; the call signs are spelled once per call
static bool alt_view(hotspot_view_t *v)
{
	v->receiving = !v->transmitting && hotspot_m17_carrier();
	if (last_call.shown == last_call.serial) {
		return false;
	}
	last_call.shown = last_call.serial;
	v->m17_call = true;
	v->m17_from_net = last_call.from_net;
	v->m17_can = last_call.can;
	m17_addr_decode(last_call.src, v->m17_src);
	m17_addr_decode(last_call.dst, v->m17_dst);
	return true;
}

static void alt_stopped(void)
{
	mem_t *m = held();

	if (m == NULL) {
		return;
	}
	session_close(m);
	m->ring_out = m->ring_in;
	m->flush = false;
}

static const hotspot_alt_t alt = {
	.active = alt_active, .poll = poll, .event = alt_event, .net_frame = alt_net_frame,
	.net_abort = hotspot_m17_net_idle, .transmitting = hotspot_m17_transmitting, .stopped = alt_stopped,
	.view = alt_view,
};

// ---- Public ----

static uint32_t fit(void)
{
	return air != NULL ? air_session_fit(air, &mode) : 0;
}

void hotspot_m17_init(const hal_air_t *a, hotspot_send_fn send)
{
	air = a;
	send_up = send;
	mem = NULL;
	mine = false;
	want = false;
	open = false;
	uplink_on = true;
	rx_overflow = false;
	tx_overflow = false;
	memset(&stats, 0, sizeof(stats));
	memset(&last_call, 0, sizeof(last_call));
	hotspot_set_alt_m17(&alt);
}

bool hotspot_m17_available(void)
{
	uint32_t f = fit();

	return (f & AIR_FIT_RX) && (f & AIR_FIT_TX);
}

void hotspot_m17_want(bool on)
{
	want = on && hotspot_m17_available();
	if (want && hotspot_running()) {
		mem_t *m = take();	// at once: the host's first frame follows within 10 ms

		if (m != NULL) {
			session_open(m, now_cache);
		}
	}
}

bool hotspot_m17_on(void)
{
	return held() != NULL;
}

void hotspot_m17_set_uplink(bool on)
{
	uplink_on = on;
}

uint8_t hotspot_m17_net_frame(const uint8_t *frame, uint32_t now_ms)
{
	mem_t *m = take();

	now_cache = now_ms;
	if (m == NULL) {
		return MMDVM_NAK_WRONG_MODE;
	}
	if (ring_count(m) >= HOTSPOT_M17_RING) {
		tx_overflow = true;
		stats.net_refused++;
		return MMDVM_NAK_FULL;
	}
	if (ring_count(m) == 0 && (!open || air_session_tx_state(&m->s) == AIR_TX_IDLE)) {
		first_ms = now_ms;
	}
	memcpy(m->ring[m->ring_in % HOTSPOT_M17_RING], frame, M17_FRAME_BYTES);
	__sync_synchronize();	// the frame is in before the index says so
	m->ring_in = (uint8_t)(m->ring_in + 1);
	stats.net_frames++;
	if (is_sync(frame, M17_SYNC_LSF)) {
		memcpy(m->net_lsf, frame, M17_FRAME_BYTES);	// for the screen: decoded at the next poll, not here
		m->net_lsf_due = true;
	}
	return 0;
}

void hotspot_m17_net_idle(void)
{
	mem_t *m = held();

	if (m == NULL) {
		return;
	}
	if (!open || air_session_tx_state(&m->s) == AIR_TX_IDLE) {
		m->ring_out = m->ring_in;	// nothing on air: no feed runs
	} else {
		m->flush = true;		// the feed drops the rest and ends after the frame on air
	}
}

uint8_t hotspot_m17_space(void)
{
	mem_t *m = held();
	int s = HOTSPOT_M17_RING - (m != NULL ? ring_count(m) : 0) - HOTSPOT_M17_SPACE_MARGIN;

	return (uint8_t)(s < 0 ? 0 : s);
}

bool hotspot_m17_transmitting(void)
{
	mem_t *m = held();

	return m != NULL && (ring_count(m) > 0 || (open && air_session_tx_state(&m->s) != AIR_TX_IDLE));
}

bool hotspot_m17_carrier(void)
{
	mem_t *m = held();

	return m != NULL && open && m->lock >= LK_LSF;
}

bool hotspot_m17_rx_overflow(void)
{
	bool o = rx_overflow;

	rx_overflow = false;
	return o;
}

bool hotspot_m17_tx_overflow(void)
{
	bool o = tx_overflow;

	tx_overflow = false;
	return o;
}

void hotspot_m17_get_stats(hotspot_m17_stats_t *s)
{
	*s = stats;
}

#endif	// CONFIG_HOTSPOT_M17
