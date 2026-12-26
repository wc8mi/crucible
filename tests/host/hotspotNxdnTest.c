// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host test of the MMDVM hotspot's NXDN mode (core/hotspot/hotspotNxdn.c, docs/spec/hotspot-nxdn.md) through mmdvm.c
// and hotspot.c, on two made-up air interface providers whose transmit queues feed each other's receivers 30 ms at a
// time: the hotspot on one, an NXDN radio on the other (core/nxdn's engine, which decodes and codes independently of
// the hotspot, which does neither). The host's frames are core/nxdn's call frames, as an MMDVM host codes them.
#include <stdio.h>
#include <string.h>
#include "hotspot/mmdvm.h"
#include "hotspot/hotspot.h"
#include "hotspot/hotspotNxdn.h"
#ifdef HSNX_REAL_SFR
#include "hotspot/hotspotSfr.h"
#endif
#include "nxdn/nxdn.h"
#include "nxdn/nxdn_engine.h"
#include "air/air_syms.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- Frames from the radio to the host ----
#define MAX_OUT 600
static struct { uint8_t b[MMDVM_FRAME_MAX]; size_t len; } out[MAX_OUT];
static int out_count;

static void io_write(const uint8_t *buf, size_t len)
{
	if (out_count < MAX_OUT && len <= MMDVM_FRAME_MAX) {
		memcpy(out[out_count].b, buf, len);
		out[out_count].len = len;
		out_count++;
	}
}
static const mmdvm_io_t io = { .write = io_write, .description = "RadioFoundry Test 0123abcd" };

static int count_out(uint8_t cmd)
{
	int n = 0;

	for (int i = 0; i < out_count; i++) {
		n += out[i].b[2] == cmd;
	}
	return n;
}

static bool nak_for(uint8_t cmd, uint8_t reason)
{
	for (int i = 0; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_NAK && out[i].b[3] == cmd && out[i].b[4] == reason) {
			return true;
		}
	}
	return false;
}

static bool answered(uint8_t cmd)
{
	for (int i = 0; i < out_count; i++) {
		if ((out[i].b[2] == MMDVM_NAK || out[i].b[2] == MMDVM_ACK) && out[i].b[3] == cmd) {
			return true;
		}
	}
	return false;
}

static bool ack_for(uint8_t cmd)
{
	for (int i = 0; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_ACK && out[i].b[3] == cmd) {
			return true;
		}
	}
	return false;
}

// ---- Fake DMR modem and radio core (the DMR side only has to start and stop) ----

static struct { int starts, stops; bool started, busy; } m;

static bool f_start(const dmr_config_t *cfg, dmr_event_cb_t cb, void *ctx) { m.starts++; m.started = true; return true; }
static void f_stop(void) { m.stops++; m.started = false; }
static void f_configure(const dmr_config_t *cfg) { }
static void f_rx_restart(void) { }
static void f_rx_lock_slot(int8_t ts) { }
static bool f_tx_begin(dmr_timing_t t, int8_t ts, dmr_access_t a) { return true; }
static bool f_tx_queue(const dmr_tx_burst_t *b) { return true; }
static uint8_t f_tx_queue_space(void) { return 8; }
static void f_tx_end(void) { }
static void f_tx_abort(void) { }
static void f_set_embedded_lc(const uint8_t lc[9]) { }
static void f_set_cc_filter(int8_t cc) { }
static bool f_is_transmitting(void) { return m.busy; }

static const hal_dmr_modem_t fake_modem = {
	.start = f_start, .stop = f_stop, .configure = f_configure, .rx_restart = f_rx_restart,
	.rx_lock_slot = f_rx_lock_slot, .tx_begin = f_tx_begin, .tx_queue = f_tx_queue,
	.tx_queue_space = f_tx_queue_space, .tx_end = f_tx_end, .tx_abort = f_tx_abort,
	.set_embedded_lc = f_set_embedded_lc, .set_cc_filter = f_set_cc_filter, .is_transmitting = f_is_transmitting,
};

static int leaves;
static bool r_enter(uint32_t rx) { return true; }
static bool r_set_freq(uint32_t rx, uint32_t tx) { return true; }
static void r_set_power(uint8_t level) { }
static void r_leave(void) { leaves++; }
static uint32_t press = 1;	// the radio's mark: 0 while TX inhibit is on, a new one after it
static bool off_in_queue;	// TX inhibit comes on as the first chunk before a key-up is queued
static uint32_t r_press_mark(void) { return press; }
static const hotspot_radio_ops_t radio_ops = {
	.enter = r_enter, .set_freq = r_set_freq, .set_power = r_set_power, .leave = r_leave,
	.press_mark = r_press_mark,
};

// ---- Two providers: 0 the hotspot's, 1 the far radio's ----

#define RX_CHUNK	72		// 30 ms of air at 2400 symbols/s
#define TX_CHUNK_MAX	144		// a rate-doubled provider's 30 ms: each symbol twice
#define DEPTH		4
#define CAPTURE		(48 * 400)
typedef struct {
	air_event_cb_t cb;
	void *ctx;
	bool open, on, begun_ev;
	bool doubled;			// sends each symbol twice (AIR_FIT_RATE_DOUBLED): what is heard is every other one
	air_tx_chunk_t q[DEPTH];
	uint8_t qn, least_qn;		// least_qn: the fewest chunks left queued after a step while keyed
	uint32_t now_us, underruns, opens;
	uint8_t cap[CAPTURE];		// what it put on air, at the air's rate
	uint32_t cap_n;
	uint32_t keyups, unkeys;
} prov_t;
static prov_t prov[2];

// What the hotspot's receiver hears while nobody transmits: steady +1, or noise (NOISE_UNIFORM: any symbol;
// NOISE_OUTER: +3 and -3 only, as clipped receiver noise slices). deaf: chunks of the far radio's transmission the
// hotspot misses (late entry)
enum { NOISE_OFF, NOISE_UNIFORM, NOISE_OUTER };
static uint8_t noise;
static uint32_t noise_seed = 1;
static unsigned deaf;

static uint8_t noise_byte(void)
{
	noise_seed ^= noise_seed << 13;
	noise_seed ^= noise_seed >> 17;
	noise_seed ^= noise_seed << 5;
	if (noise == NOISE_UNIFORM) {
		return (uint8_t)noise_seed;
	}
	uint8_t b = 0;

	for (int k = 0; k < 4; k++) {
		b = (uint8_t)((b << 2) | (((noise_seed >> k) & 1) ? 3 : 1));
	}
	return b;
}

static void ev(prov_t *p, uint8_t kind, const air_chunk_t *c)
{
	air_event_t e = { .kind = kind, .t_us = p->now_us, .chunk = c };

	if (p->cb) {
		p->cb(&e, p->ctx);
	}
}

static void deliver(prov_t *to, const uint8_t *syms, uint16_t n)
{
	int8_t soft[TX_CHUNK_MAX];
	air_chunk_t c = { .t_us = to->now_us, .nsyms = n, .sync_at = -1, .hard = syms, .soft = soft };

	for (uint16_t i = 0; i < n; i++) {
		soft[i] = (int8_t)(air_sym_level(air_sym_get(syms, i)) * AIR_SOFT_OUTER / 3);
	}
	if (to->open && !to->on) {
		ev(to, AIR_EV_RX, &c);
	}
}

static void capture(prov_t *p, const uint8_t *syms, uint16_t n)
{
	for (uint16_t i = 0; i < n / 4 && p->cap_n < CAPTURE; i++) {
		p->cap[p->cap_n++] = syms[i];
	}
}

// 30 ms of air
static void step(uint8_t i)
{
	prov_t *p = &prov[i], *far = &prov[i ^ 1];

	p->now_us += 30000;
	if (!p->on) {
		if (!far->on) {
			uint8_t c[RX_CHUNK / 4];

			for (int k = 0; k < RX_CHUNK / 4; k++) {
				c[k] = noise != NOISE_OFF ? noise_byte() : 0;
			}
			deliver(p, c, RX_CHUNK);
		}
		return;
	}
	if (!p->begun_ev) {
		p->begun_ev = true;
		p->keyups++;
		ev(p, AIR_EV_TX_STARTED, NULL);
	}
	if (!p->qn) {
		uint8_t idle[RX_CHUNK / 4];

		memset(idle, 0x5F, sizeof(idle));
		p->underruns++;
		capture(p, idle, RX_CHUNK);
		deliver(far, idle, RX_CHUNK);
		ev(p, AIR_EV_TX_UNDERRUN, NULL);
		return;
	}
	air_tx_chunk_t c = p->q[0];
	uint8_t heard[TX_CHUNK_MAX / 4];
	uint16_t n = c.nsyms;

	memmove(p->q, p->q + 1, (size_t)(--p->qn) * sizeof(c));
	if (p->doubled) {
		memset(heard, 0, sizeof(heard));
		n = (uint16_t)(c.nsyms / 2);
		for (uint16_t k = 0; k < n; k++) {
			CHECK(air_sym_get(c.syms, (uint16_t)(2 * k)) == air_sym_get(c.syms, (uint16_t)(2 * k + 1)));
			air_sym_put(heard, k, air_sym_get(c.syms, (uint16_t)(2 * k)));
		}
	} else {
		memcpy(heard, c.syms, (size_t)(n + 3) / 4);
	}
	capture(p, heard, n);
	if (i == 1 && deaf > 0) {
		deaf--;
		memset(heard, 0, sizeof(heard));
	}
	deliver(far, heard, n);
	if (c.flags & AIR_TX_LAST) {
		p->on = false;
		p->unkeys++;
		ev(p, AIR_EV_TX_DONE, NULL);
	} else {
		if (p->qn < p->least_qn) {
			p->least_qn = p->qn;	// what was left on air before the feed tops the queue up
		}
		ev(p, AIR_EV_TX_SPACE, NULL);
	}
}

static uint32_t p_fit(uint8_t i, const air_profile_t *pr)
{
	if (pr->sym_rate != 2400) {
		return 0;
	}
	return AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT | (prov[i].doubled ? AIR_FIT_RATE_DOUBLED : 0);
}
static bool p_open(uint8_t i, air_event_cb_t cb, void *ctx)
{
	prov[i].cb = cb;
	prov[i].ctx = ctx;
	prov[i].open = true;
	prov[i].on = false;
	prov[i].qn = 0;
	prov[i].opens++;
	return true;
}
static void p_close(uint8_t i) { prov[i].open = prov[i].on = false; prov[i].cb = NULL; prov[i].qn = 0; }
static bool p_begin(uint8_t i)
{
	if (!prov[i].qn) {
		return false;
	}
	prov[i].on = true;
	prov[i].begun_ev = false;
	prov[i].least_qn = DEPTH;
	return true;
}
static bool p_queue(uint8_t i, const air_tx_chunk_t *c)
{
	if (prov[i].qn == DEPTH) {
		return false;
	}
	prov[i].q[prov[i].qn++] = *c;
	if (off_in_queue && i == 0 && !prov[i].on) {
		off_in_queue = false;
		press = 0;
	}
	return true;
}
static void p_end(uint8_t i) { if (prov[i].qn) prov[i].q[prov[i].qn - 1].flags |= AIR_TX_LAST; }
static void p_abort(uint8_t i)
{
	bool was = prov[i].on;

	prov[i].qn = 0;
	prov[i].on = false;
	if (was) {
		prov[i].unkeys++;
		ev(&prov[i], AIR_EV_TX_DONE, NULL);	// as the drivers: nothing is reported for a transmission that never began
	}
}

#define PROVIDER(i) \
	static uint32_t fit##i(const air_profile_t *pr) { return p_fit(i, pr); } \
	static bool open##i(const air_profile_t *pr, air_event_cb_t cb, void *ctx) { (void)pr; return p_open(i, cb, ctx); } \
	static void close##i(void) { p_close(i); } \
	static void restart##i(void) { } \
	static bool begin##i(void) { return p_begin(i); } \
	static bool queue##i(const air_tx_chunk_t *c) { return p_queue(i, c); } \
	static uint8_t space##i(void) { return (uint8_t)(DEPTH - prov[i].qn); } \
	static void end##i(void) { p_end(i); } \
	static void abort##i(void) { p_abort(i); } \
	static uint32_t now##i(void) { return prov[i].now_us; } \
	static hal_air_t air##i = { fit##i, open##i, close##i, restart##i, begin##i, queue##i, space##i, end##i, \
				    abort##i, now##i, NULL, NULL, NULL, NULL, RX_CHUNK, DEPTH, 60, 100 };
PROVIDER(0)
PROVIDER(1)

// ---- The far radio: core/nxdn's engine ----

#define FAR_UNIT	4001
#define FAR_GROUP	200
#define FAR_RAN		12

static struct {
	nxdn_engine_t e;
	unsigned starts, ends, nvoice;
	nxdn_call_t call;
	unsigned made, taken;	// voice frames the far radio's encoder has ready, and those it took
} far;

static const uint8_t silence[NXDN_EHR_BYTES] = { 0xb9, 0xe8, 0x81, 0x52, 0x61, 0x73, 0x00, 0x2a, 0x6b };

static void h_start(const nxdn_call_t *c, void *ctx) { far.starts++; far.call = *c; }
static void h_update(const nxdn_call_t *c, void *ctx) { far.call = *c; }
static void h_voice(const uint8_t ehr[NXDN_EHR_BYTES], void *ctx) { far.nvoice++; }
static void h_end(void *ctx) { far.ends++; }
static bool h_tx(uint8_t ehr[NXDN_EHR_BYTES], void *ctx)
{
	if (far.taken == far.made) {
		return false;
	}
	for (int i = 0; i < NXDN_EHR_BYTES; i++) {
		ehr[i] = (uint8_t)(far.taken * 7 + i + 1);
	}
	far.taken++;
	return true;
}
static const nxdn_engine_hooks_t hooks = { .rx_start = h_start, .rx_update = h_update, .rx_voice = h_voice,
					   .rx_end = h_end, .tx_voice = h_tx };

static void far_begin(void)
{
	nxdn_engine_cfg_t cfg = { .rx_ran = NXDN_RAN_ANY, .tx_ran = FAR_RAN, .unit_id = FAR_UNIT,
				  .tx_call_type = NXDN_CALL_GROUP, .tx_dst = FAR_GROUP, .silence = silence };

	memset(&far, 0, sizeof(far));
	CHECK(nxdn_engine_begin(&far.e, &air1, &cfg, &hooks, NULL));
}

// ---- Time and the host ----

static uint32_t now = 1000;
static uint32_t air_ms;

static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 5) {
		now += 5;
		air_ms += 5;
		if (air_ms >= 30) {
			air_ms -= 30;
			step(0);
			step(1);
		}
		mmdvm_poll(now);
	}
}

static void host(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	uint8_t f[MMDVM_FRAME_MAX];

	f[0] = 0xE0;
	f[1] = (uint8_t)(len + 3);
	f[2] = cmd;
	if (len > 0) {
		memcpy(f + 3, payload, len);
	}
	mmdvm_frame(f, (uint16_t)(len + 3), now);
}

static void to_modem(const uint8_t *frame)
{
	uint8_t p[1 + NXDN_FRAME_BYTES];

	p[0] = 0;
	memcpy(p + 1, frame, NXDN_FRAME_BYTES);
	host(MMDVM_NXDN_DATA, p, sizeof(p));
}

static void set_mode(uint8_t mode)
{
	host(MMDVM_SET_MODE, &mode, 1);
}

static const uint8_t *status(size_t *len)
{
	int before = out_count;

	host(MMDVM_GET_STATUS, NULL, 0);
	CHECK(out_count == before + 1 && out[before].b[2] == MMDVM_GET_STATUS);
	*len = out[before].len;
	return out[before].b;
}

static void set_config(uint8_t modes, uint8_t hang)
{
	uint8_t p[23] = { 0x80, modes, 0x0A, 0x00, 0x80, 0x80, 0x01, 0x00, 0x80, 0x80, 0x80, 0x80,
			  0x80, 0x80, 0x80, 0x80, 0x04, 0x80, 0x80, 0x05, 0x05, 0x80, hang };

	host(MMDVM_SET_CONFIG, p, sizeof(p));
}

static void start_doubled(uint8_t modes, bool doubled)
{
	static const uint8_t freq[14] = { 0x00, 0x50, 0x2E, 0xE5, 0x19, 0x50, 0x2E, 0xE5, 0x19, 0x00, 0x40, 0x0E, 0xCF, 0x19 };

	mmdvm_end();
	memset(prov, 0, sizeof(prov));
	prov[0].doubled = doubled;
	air0.tx_chunk_syms = doubled ? TX_CHUNK_MAX : RX_CHUNK;
	noise = NOISE_OFF;
	deaf = 0;
	memset(&m, 0, sizeof(m));
	hotspot_init(&fake_modem, mmdvm_send);
	hotspot_set_radio(&radio_ops);
	mmdvm_init(&io);
	hotspot_nxdn_init(&air0, mmdvm_send);
	far_begin();
	out_count = 0;
	host(MMDVM_GET_VERSION, NULL, 0);
	host(MMDVM_SET_FREQ, freq, sizeof(freq));
	set_config(modes, 5);
	set_mode(MMDVM_MODE_IDLE);
	run(50);
	out_count = 0;
}

static void start(uint8_t modes)
{
	start_doubled(modes, false);
}

// ---- Frames: a call as an MMDVM host codes it (core/nxdn's call layer), the preamble left out ----

#define MAX_FRAMES 40
static uint8_t frames[MAX_FRAMES][NXDN_FRAME_BYTES];

// nvoice voice frames (4 VCH each) between the VCALL frame and the TX_REL frame; returns the frames made
static unsigned make_call(uint16_t src, uint16_t dst, uint8_t ran, unsigned nvoice)
{
	nxdn_vcall_t v = { .msg = NXDN_MSG_VCALL, .call_type = NXDN_CALL_GROUP, .voice_opt = NXDN_VOICE_4800_EHR,
			   .src = src, .dst = dst };
	nxdn_call_tx_t t;
	unsigned n = 0, vch = 0;

	nxdn_call_tx_begin(&t, &v, ran, NXDN_DIR_OUTBOUND, false);
	for (unsigned guard = 0; guard < 10000 && !nxdn_call_tx_done(&t); guard++) {
		uint16_t first;
		uint16_t r = nxdn_call_tx_ready(&t, &first);

		if (r > 0) {
			if (t.nsyms == NXDN_FRAME_SYMS && first == 0 && n < MAX_FRAMES) {
				memcpy(frames[n++], nxdn_call_tx_syms(&t), NXDN_FRAME_BYTES);
			}
			nxdn_call_tx_sent(&t, r);
		} else if (nxdn_call_tx_wants_voice(&t) && vch < 4 * nvoice) {
			uint8_t ehr[NXDN_EHR_BYTES];

			memset(ehr, (int)(vch + 1), sizeof(ehr));
			CHECK(nxdn_call_tx_voice(&t, ehr));
			vch++;
		} else if (!t.ending) {
			nxdn_call_tx_end(&t, silence);
		} else {
			break;
		}
	}
	return n;
}

static int find(const prov_t *p, const uint8_t *b, uint32_t n, uint32_t from)
{
	for (uint32_t i = from; i + n <= p->cap_n; i++) {
		if (memcmp(p->cap + i, b, n) == 0) {
			return (int)i;
		}
	}
	return -1;
}

// The far radio sends a call of nframes voice frames' worth of VCH (4 each); abort_after: steps until the carrier is
// cut (0 never)
static void far_call(unsigned nvch, unsigned abort_after)
{
	unsigned t = 0;

	far.made = 4;
	far.taken = 0;
	CHECK(nxdn_engine_tx_prepare(&far.e) && nxdn_engine_tx_go(&far.e));
	while (nxdn_engine_tx_state(&far.e) != AIR_TX_DONE && t < 3000) {
		if (far.made < nvch && (t % 8) != 7) {
			far.made += 1;
		}
		if (far.made >= nvch && far.taken >= nvch) {
			nxdn_engine_tx_stop(&far.e);
		}
		run(30);
		t++;
		if (abort_after && t == abort_after) {
			nxdn_engine_tx_abort(&far.e);
		}
	}
	nxdn_engine_tx_clear(&far.e);
	run(800);
}

// The uplink's NXDN frames in order: their flag bytes (0xFF for NXDN_LOST)
static int uplink(uint8_t *flags, int max)
{
	int n = 0;

	for (int i = 0; i < out_count && n < max; i++) {
		if (out[i].b[2] == MMDVM_NXDN_DATA) {
			CHECK(out[i].len == 3 + 1 + NXDN_FRAME_BYTES || out[i].len == 3 + 1 + NXDN_FRAME_BYTES + 2);	// RSSI if known
			flags[n++] = out[i].b[3];
		} else if (out[i].b[2] == MMDVM_NXDN_LOST) {
			CHECK(out[i].len == 3);
			flags[n++] = 0xFF;
		}
	}
	return n;
}

// ---- Tests ----

// SET_CONFIG with NXDN (10) is ACKed; the status stays 13 bytes with NXDN's space at frame offset 11; SET_MODE 05
// ACKed, the state reads 05. DMR alone: SET_MODE 05 refused, NXDN data with 2
static void test_setup(void)
{
	size_t n;
	const uint8_t *s;

	start(MMDVM_MODE_BIT_NXDN);
	out_count = 0;
	set_config(MMDVM_MODE_BIT_NXDN, 5);
	CHECK(out_count == 1 && ack_for(MMDVM_SET_CONFIG));
	run(20);
	s = status(&n);
	CHECK(n == 13 && s[3] == MMDVM_MODE_BIT_NXDN && s[4] == MMDVM_MODE_IDLE);
	CHECK(s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN && s[13 - 1] == 0);
	CHECK(hotspot_nxdn_on() && m.stops >= 1 && prov[0].open);

	out_count = 0;
	set_mode(MMDVM_MODE_NXDN);
	CHECK(ack_for(MMDVM_SET_MODE));
	s = status(&n);
	CHECK(s[4] == MMDVM_MODE_NXDN);
	set_mode(MMDVM_MODE_IDLE);
	s = status(&n);
	CHECK(s[4] == MMDVM_MODE_IDLE);

	set_config(MMDVM_MODE_BIT_DMR, 5);
	run(20);
	out_count = 0;
	s = status(&n);
	CHECK(n == 13 && s[3] == MMDVM_MODE_BIT_DMR && s[11] == 0 && !hotspot_nxdn_on() && m.started && !prov[0].open);
	set_mode(MMDVM_MODE_NXDN);
	CHECK(nak_for(MMDVM_SET_MODE, MMDVM_NAK_INVALID));
	CHECK(make_call(1, 2, 1, 1) >= 3);
	to_modem(frames[0]);
	CHECK(nak_for(MMDVM_NXDN_DATA, MMDVM_NAK_WRONG_MODE));

	// A frame of the wrong length: NAK 4
	uint8_t p[50];

	start(MMDVM_MODE_BIT_NXDN);
	memset(p, 0, sizeof(p));
	out_count = 0;
	host(MMDVM_NXDN_DATA, p, 48);
	CHECK(nak_for(MMDVM_NXDN_DATA, MMDVM_NAK_INVALID));
	out_count = 0;
	host(MMDVM_NXDN_DATA, p, 50);
	CHECK(nak_for(MMDVM_NXDN_DATA, MMDVM_NAK_INVALID));
}

// A network call paced as a host paces it (a frame each 80 ms, no reply to any): on air the reference pattern, the
// preamble's tail (57 75 FD), then every frame back to back; the transmitter off a few frames after the last one (no
// end in NXDN's MMDVM commands: the hang). The far radio hears the call with its IDs and voice
static void test_net_call_on(bool doubled)
{
	size_t n;
	const uint8_t *s;
	bool tx_all = true;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 6);

	start_doubled(MMDVM_MODE_BIT_NXDN, doubled);
	CHECK(nf == 8);
	out_count = 0;
	to_modem(frames[0]);
	CHECK(!answered(MMDVM_NXDN_DATA));
	s = status(&n);
	CHECK(s[4] == MMDVM_MODE_NXDN && (s[5] & MMDVM_STATUS_TX));	// the state switched on the frame taken
	for (unsigned k = 1; k < nf; k++) {
		run(80);
		to_modem(frames[k]);
		s = status(&n);
		tx_all = tx_all && (s[5] & MMDVM_STATUS_TX);
		CHECK(s[11] >= 2);
	}
	CHECK(tx_all && !answered(MMDVM_NXDN_DATA));
	run(1500);
	s = status(&n);
	CHECK(!(s[5] & MMDVM_STATUS_TX) && s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN);
	CHECK(prov[0].keyups == 1 && prov[0].unkeys == 1 && prov[0].underruns == 0);

	int at = find(&prov[0], frames[0], NXDN_FRAME_BYTES, 0);

	CHECK(at >= 6);
	for (int i = 0; at >= 6 && i < at - 3; i++) {
		CHECK(prov[0].cap[i] == 0x5F);
	}
	CHECK(at >= 3 && prov[0].cap[at - 3] == 0x57 && prov[0].cap[at - 2] == 0x75 && prov[0].cap[at - 1] == 0xFD);
	for (unsigned k = 0; at >= 0 && k < nf; k++) {
		CHECK(memcmp(prov[0].cap + at + NXDN_FRAME_BYTES * k, frames[k], NXDN_FRAME_BYTES) == 0);
	}
	CHECK(at >= 0 && prov[0].cap_n - (uint32_t)(at + NXDN_FRAME_BYTES * nf) <=
			 NXDN_FRAME_BYTES * (HOTSPOT_NXDN_HANG_FRAMES + 1));

	CHECK(far.starts == 1 && far.ends == 1 && !far.call.late && far.call.have_vcall);
	CHECK(far.call.vcall.src == FAR_UNIT && far.call.vcall.dst == FAR_GROUP && far.call.ran == FAR_RAN);
	CHECK(far.nvoice == 4 * 6);
	hotspot_air_stats_t st;

	hotspot_air_get_stats(&st);
	printf("hotspotNxdn net call%s: %u frames on air, %u fill, %u bytes before the first frame\n",
	       doubled ? " (rate-doubled)" : "", (unsigned)st.tx_frames, (unsigned)st.tx_fill, (unsigned)at);
}

static void test_net_call(void)
{
	test_net_call_on(false);
}

// A provider that sends each symbol twice (AIR_FIT_RATE_DOUBLED, NXDN48 on the HR_C7000): the same call goes out
// intact, every symbol doubled. With the host's frames late, the feed keeps the lead counted in the provider's
// symbols: fill tops the queue up once less than the lead and a chunk is left (60 ms + 30 ms, three chunks of 144),
// so never fewer than two chunks are left on air. Counted at the air's rate (the bug air_session_tx_lead fixed), the
// lead is half that and one chunk is left
static void test_doubled(void)
{
	hotspot_air_stats_t st;

	test_net_call_on(true);

	CHECK(make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 1) == 3);
	start_doubled(MMDVM_MODE_BIT_NXDN, true);
	to_modem(frames[0]);
	run(80);
	to_modem(frames[1]);
	run(400);			// both frames on air, the dry spell begun
	prov[0].least_qn = DEPTH;
	hotspot_air_get_stats(&st);
	for (unsigned i = 0; i < 100 && st.tx_fill < HOTSPOT_NXDN_HANG_FRAMES; i++) {
		run(30);
		hotspot_air_get_stats(&st);
	}
	unsigned least = prov[0].least_qn;

	run(1000);
	hotspot_air_get_stats(&st);
	printf("hotspotNxdn dry spell (rate-doubled): %u fill frames, least %u chunks left on air\n", (unsigned)st.tx_fill,
	       least);
	CHECK(least >= 2 && st.tx_fill == HOTSPOT_NXDN_HANG_FRAMES && prov[0].underruns == 0 && prov[0].unkeys == 1);
}

// A call from the far radio goes up as NXDN_DATA from its first frame, flag 01 per frame with an FSW, the frame's 48
// bytes as on air; then, the carrier gone, five frames without an FSW (flag 00) and NXDN_LOST, as MMDVM does
static void test_uplink(void)
{
	uint8_t flags[200];
	int n;

	start(MMDVM_MODE_BIT_NXDN);
	out_count = 0;
	far_call(24, 0);
	n = uplink(flags, 200);
	CHECK(n >= 8 + 6 && flags[n - 1] == 0xFF);
	int synced = 0;

	for (int k = 0; k < n - 6; k++) {
		synced += flags[k] == 1;
	}
	CHECK(synced == n - 6 && flags[0] == 1);
	for (int k = n - 6; k < n - 1; k++) {
		CHECK(flags[k] == 0);
	}
	CHECK(count_out(MMDVM_NXDN_LOST) == 1);

	// The first frame up: the far radio's VCALL frame, FSW first, which core/nxdn decodes
	for (int i = 0; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_NXDN_DATA) {
			const uint8_t *f = out[i].b + 4;
			nxdn_fec_work_t w;
			uint8_t msg[NXDN_FACCH1_BYTES];
			nxdn_vcall_t v;
			int lich = nxdn_lich_get(f, NULL);

			CHECK(f[0] == 0xCD && f[1] == 0xF5 && (f[2] & 0xF0) == 0x90);
			CHECK(lich >= 0 && NXDN_LICH_USC(lich) == NXDN_USC_SACCH_NS);
			CHECK(nxdn_facch1_get(f, NULL, 0, &w, msg) >= 0 && nxdn_vcall_parse(msg, &v));
			CHECK(v.msg == NXDN_MSG_VCALL && v.src == FAR_UNIT && v.dst == FAR_GROUP);
			break;
		}
	}

	// The carrier cut mid-call: frames, five flywheel frames, NXDN_LOST
	out_count = 0;
	far_call(60, 12);
	n = uplink(flags, 200);
	CHECK(n >= 7 && flags[n - 1] == 0xFF && flags[n - 2] == 0 && flags[n - 6] == 0 && flags[n - 7] == 1);
	CHECK(count_out(MMDVM_NXDN_LOST) == 1);
}

// DMR and NXDN both enabled: DMR holds the radio in idle; NXDN data in idle hands it to NXDN, SET_MODE 00 gives it back
// once the transmission is over
static void test_dmr_and_nxdn(void)
{
	size_t n;
	const uint8_t *s;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 2);

	start(MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN);
	s = status(&n);
	CHECK(n == 13 && s[3] == (MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN) && m.started && !hotspot_nxdn_on());
	CHECK(s[11] == 0 || s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN);
	out_count = 0;
	for (unsigned k = 0; k < nf; k++) {
		to_modem(frames[k]);
		run(80);
	}
	CHECK(out_count == 0 && hotspot_nxdn_on() && !m.started);
	s = status(&n);
	CHECK(s[4] == MMDVM_MODE_NXDN);
	run(1000);
	set_mode(MMDVM_MODE_IDLE);
	run(600);
	CHECK(!hotspot_nxdn_on() && m.started && far.starts == 1);
}

// The receiver on an idle channel: two minutes of uniform noise send nothing up; a minute of outer-only noise (every
// sync pattern is outer symbols only, the worst case) a few frames at most, each call ending in NXDN_LOST. A real call
// heard through the noise still goes up
static void test_noise(void)
{
	hotspot_air_stats_t st;
	hotspot_nxdn_stats_t x;
	uint8_t flags[200];

	start(MMDVM_MODE_BIT_NXDN);
	noise = NOISE_UNIFORM;
	run(120000);
	hotspot_air_get_stats(&st);
	hotspot_nxdn_get_stats(&x);
	printf("hotspotNxdn noise: uniform 120 s: %u frames up, %u late entries unconfirmed\n", (unsigned)st.rx_frames,
	       (unsigned)x.rx_unconfirmed);
	CHECK(out_count == 0 && st.rx_frames == 0 && st.rx_lost == 0);

	start(MMDVM_MODE_BIT_NXDN);
	noise = NOISE_OUTER;
	run(60000);
	hotspot_air_get_stats(&st);
	hotspot_nxdn_get_stats(&x);
	printf("hotspotNxdn noise: outer only 60 s: %u frames up, %u NXDN_LOST, %u late entries unconfirmed\n",
	       (unsigned)st.rx_frames, (unsigned)st.rx_lost, (unsigned)x.rx_unconfirmed);
	CHECK(st.rx_lost <= 3 && st.rx_frames <= 8 * st.rx_lost);
	CHECK(x.vcall_ok == 0);

	out_count = 0;
	far_call(16, 0);
	int n = uplink(flags, 200);

	CHECK(n >= 8 && flags[n - 1] == 0xFF && count_out(MMDVM_NXDN_LOST) >= 1);
	hotspot_nxdn_get_stats(&x);
	CHECK(x.vcall_ok >= 1);
}

// Late entry: the hotspot misses the start of the far radio's call (preamble and first frames). The first frame heard
// is held until the next one's FSW confirms the lock, then both go up, flag 01; none lost in between. The screen shows
// the call from its TX_REL frame at the end
static void test_late_entry(void)
{
	uint8_t flags[200];
	hotspot_nxdn_stats_t x;
	hotspot_view_t v;

	start(MMDVM_MODE_BIT_NXDN);
	deaf = 9;			// 270 ms: the lead-in, the preamble, the VCALL frame and the start of the next
	out_count = 0;
	far_call(24, 0);
	int n = uplink(flags, 200);

	CHECK(n >= 8 && flags[0] == 1 && flags[n - 1] == 0xFF);
	for (int k = 0; k < n - 6; k++) {
		CHECK(flags[k] == 1);
	}
	for (int i = 0; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_NXDN_DATA) {
			int lich = nxdn_lich_get(out[i].b + 4, NULL);

			CHECK(lich >= 0 && NXDN_LICH_USC(lich) != NXDN_USC_SACCH_NS);	// the VCALL frame was missed
			break;
		}
	}
	hotspot_nxdn_get_stats(&x);
	CHECK(x.rx_unconfirmed == 0);
	hotspot_get_view(&v);
	CHECK(v.air && v.air_call && !v.air_from_net && strcmp(v.air_src, "4001") == 0 && strcmp(v.air_dst, "200") == 0);
}

// The screen's view while NXDN holds the radio: no call before one; a network call from the frames the host wrote,
// decoded at the next poll; an RF call from its first frame as it goes up; the RAN with each
static void test_screen(void)
{
	hotspot_view_t v;
	hotspot_nxdn_stats_t x;
	unsigned nf = make_call(1234, 65000, 5, 2);

	start(MMDVM_MODE_BIT_NXDN);
	hotspot_get_view(&v);
	CHECK(v.air && !v.air_call);
	for (unsigned k = 0; k < nf; k++) {
		to_modem(frames[k]);
		run(80);
	}
	run(20);
	hotspot_get_view(&v);
	CHECK(v.air_call && v.air_from_net && v.air_code_name != NULL && strcmp(v.air_code_name, "RAN") == 0);
	CHECK(v.air_code == 5 && strcmp(v.air_src, "1234") == 0 && strcmp(v.air_dst, "65000") == 0 && v.air_group);
	hotspot_nxdn_get_stats(&x);
	CHECK(x.vcall_ok == 2 && x.vcall_bad == 0);	// the VCALL frame and the TX_REL frame
	run(1500);

	far_call(12, 0);
	hotspot_get_view(&v);
	CHECK(v.air_call && !v.air_from_net && v.air_code == FAR_RAN && strcmp(v.air_src, "4001") == 0 &&
	      strcmp(v.air_dst, "200") == 0);
}

// The SFR (a stand-in extension) with NXDN enabled: NXDN's space is inside the base status (frame offset 11), so a
// duplex SET_CONFIG still reaches the SFR as not simplex, and its bytes still follow byte 12 (docs/spec/hotspot-air.md
// 3). M17's space at 13 turns the SFR off instead (hotspotM17Test)
static struct { int calls; bool simplex; } ext_seen;
static void x_config(bool simplex, uint32_t rx_hz, uint32_t tx_hz) { ext_seen.calls++; ext_seen.simplex = simplex; }
static uint8_t x_extra(uint8_t *buf, uint8_t max)
{
	buf[0] = 0xAB;
	buf[1] = 0xCD;
	return 2;
}
static const mmdvm_ext_t fake_sfr = { .status_extra = x_extra, .config_changed = x_config };

static void test_sfr_coexists(void)
{
	uint8_t p[23] = { 0x00, MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN, 0x0A, 0x00, 0x80, 0x80, 0x01, 0x00, 0x80, 0x80,
			  0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x04, 0x80, 0x80, 0x05, 0x05, 0x80, 5 };	// duplex
	size_t n;
	const uint8_t *s;

	start(MMDVM_MODE_BIT_NXDN);
	mmdvm_set_ext(&fake_sfr);
	memset(&ext_seen, 0, sizeof(ext_seen));
	host(MMDVM_SET_CONFIG, p, sizeof(p));
	run(20);
	CHECK(ext_seen.calls >= 1 && !ext_seen.simplex);
	s = status(&n);
	CHECK(n == 15 && s[3] == (MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN) && s[13] == 0xAB && s[14] == 0xCD);
	CHECK(s[11] == 0 || s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN);
	p[1] = MMDVM_MODE_BIT_NXDN;
	host(MMDVM_SET_CONFIG, p, sizeof(p));
	run(20);
	s = status(&n);
	CHECK(!ext_seen.simplex && n == 15 && s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN && s[13] == 0xAB);
	mmdvm_set_ext(NULL);
}

#ifdef HSNX_REAL_SFR
// The real SFR (hotspotNxdnTestSfr, HSNX_REAL_SFR; CONFIG_SFR alone defaults on in config.h): a duplex SET_CONFIG or
// SET_FREQ with RX = TX while NXDN holds the radio makes the SFR wanted, but it stays off until NXDN gives the radio
// back. Turned on there, it would take back the memory lent to NXDN, start its runner on the stopped DMR modem, call
// itself repeating through NXDN's transmission and put its space in the status's slot bytes. Its poll turns it on after
// the give-back
static bool sfr_on(void)
{
	hotspot_sfr_view_t v;

	hotspot_sfr_get_view(&v);
	return v.on;
}

static void test_sfr_real(void)
{
	static const uint8_t freq[14] = { 0x00, 0x50, 0x2E, 0xE5, 0x19, 0x50, 0x2E, 0xE5, 0x19, 0x00, 0x40, 0x0E, 0xCF,
					  0x19 };	// RX = TX
	uint8_t p[23] = { 0x00, MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN, 0x0A, MMDVM_MODE_NXDN, 0x80, 0x80, 0x01, 0x00,
			  0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x04, 0x80, 0x80, 0x05, 0x05, 0x80, 5 };	// duplex
	size_t n;
	const uint8_t *s;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 6);
	bool repeating = false, slots_zero = true;

	start(MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN);
	hotspot_sfr_init();
	set_mode(MMDVM_MODE_NXDN);
	run(20);
	CHECK(hotspot_nxdn_on() && hotspot_dmr_held() && !m.started && !sfr_on());
	host(MMDVM_SET_CONFIG, p, sizeof(p));
	host(MMDVM_SET_FREQ, freq, sizeof(freq));
	run(20);
	CHECK(hotspot_nxdn_on() && hotspot_dmr_held() && !m.started && !sfr_on());
	for (unsigned k = 0; k < nf; k++) {
		to_modem(frames[k]);
		run(80);
		s = status(&n);
		repeating = repeating || hotspot_sfr_repeating();
		slots_zero = slots_zero && (s[7] == 0) && (s[8] == 0);
	}
	CHECK(!repeating && slots_zero && !sfr_on());
	run(1500);
	int at = find(&prov[0], frames[0], NXDN_FRAME_BYTES, 0);

	for (unsigned k = 0; at >= 0 && k < nf; k++) {
		CHECK(memcmp(prov[0].cap + at + NXDN_FRAME_BYTES * k, frames[k], NXDN_FRAME_BYTES) == 0);
	}
	CHECK(at >= 0 && far.starts == 1 && far.ends == 1 && far.nvoice == 4 * 6);
	set_mode(MMDVM_MODE_IDLE);
	run(200);
	CHECK(!hotspot_nxdn_on() && !hotspot_dmr_held() && m.started && sfr_on());	// the SFR, after
	s = status(&n);
	CHECK(n >= 13 && s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN);
	mmdvm_set_ext(NULL);
	hotspot_set_alt(NULL);
}
#endif

// ---- The transmit guard (docs/spec/mmdvm-protocol.md 2.15): generic in hotspot.c, NXDN held to it too ----

// Feeds a long network call, a frame every 80 ms (the air's rate), until the guard trips or max frames went in;
// returns the frames fed
static unsigned feed_until_trip(unsigned nf, unsigned max)
{
	hotspot_stats_t st;
	unsigned k = 0;

	for (; k < max; k++) {
		to_modem(frames[k % nf]);
		run(80);
		hotspot_get_stats(&st);
		if (st.guard_trips + st.guard_duty_trips > 0) {
			return k + 1;
		}
	}
	return k;
}

// A key-up longer than max_key_s is cut off. In the cool-down NXDN frames get NAK 2, the NXDN space is 0 and
// nothing keys up, but SET_MODE idle still gives the radio back to DMR; after it the space is back and a call keys up
static void test_guard_key_limit(void)
{
	size_t n;
	const uint8_t *s;
	hotspot_stats_t st;
	hotspot_view_t v;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 38);

	start(MMDVM_MODE_BIT_DMR | MMDVM_MODE_BIT_NXDN);
	hotspot_set_guard(0, 2, 1, 100, 0);		// 2 s a key-up, 1 s to cool down, no duty limit
	set_mode(MMDVM_MODE_NXDN);
	unsigned k = feed_until_trip(nf, 60);		// 4.8 s, if nothing stops it

	hotspot_get_stats(&st);
	hotspot_get_view(&v);
	// keyed once the prebuffer (3 frames) is in, 160 ms after the first; cut 2 s on
	CHECK(st.guard_trips == 1 && st.guard_duty_trips == 0 && v.cooling && k >= 26 && k <= 30);
	CHECK(prov[0].keyups == 1 && prov[0].unkeys == 1 && !prov[0].on);
	run(100);
	s = status(&n);
	CHECK(s[11] == 0 && !(s[5] & MMDVM_STATUS_TX));
	out_count = 0;
	to_modem(frames[0]);
	CHECK(nak_for(MMDVM_NXDN_DATA, MMDVM_NAK_WRONG_MODE));
	run(300);
	CHECK(prov[0].keyups == 1);			// nothing keys up in the cool-down
	set_mode(MMDVM_MODE_IDLE);
	run(100);
	CHECK(!hotspot_nxdn_on() && m.started);		// the radio back to DMR, in the cool-down too
	run(700);
	hotspot_get_view(&v);
	s = status(&n);
	CHECK(!v.cooling && s[11] == HOTSPOT_NXDN_RING - HOTSPOT_AIR_SPACE_MARGIN);
	nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 1);
	for (unsigned i = 0; i < nf; i++) {
		to_modem(frames[i]);
		run(80);
	}
	run(1000);
	CHECK(prov[0].keyups == 2 && prov[0].unkeys == 2);	// keys up again after it
	hotspot_set_guard(0, 0, 0, 0, 0);
}

// The duty budget: a call shorter than max_key_s uses it up (a window of 3 s at 50 %: full after 3 s keyed); the
// cool-down then lasts past cooldown_s, until the bucket is half empty (1.5 s)
static void test_guard_duty(void)
{
	size_t n;
	const uint8_t *s;
	hotspot_stats_t st;
	hotspot_view_t v;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 38);

	start(MMDVM_MODE_BIT_NXDN);
	hotspot_set_guard(0, 600, 1, 50, 3);
	unsigned k = feed_until_trip(nf, 60);

	hotspot_get_stats(&st);
	hotspot_get_view(&v);
	CHECK(st.guard_duty_trips == 1 && st.guard_trips == 0 && v.cooling && k >= 38 && k <= 42);
	out_count = 0;
	to_modem(frames[0]);
	CHECK(nak_for(MMDVM_NXDN_DATA, MMDVM_NAK_WRONG_MODE));
	s = status(&n);
	CHECK(s[11] == 0 && !prov[0].on);
	run(1200);
	hotspot_get_view(&v);
	CHECK(v.cooling && v.duty_fill > 50);		// past cooldown_s, the bucket still over half full
	run(500);
	hotspot_get_view(&v);
	CHECK(!v.cooling && v.duty_fill <= 50);
	hotspot_set_guard(0, 0, 0, 0, 0);
}

// A cool-down that starts while the key-up is on air (the lead-in, before the preamble): the transmission stops
// there, and the next call after the cool-down starts over with the whole lead-in and preamble, not the rest of the
// cut one's
static void test_guard_mid_keyup(void)
{
	hotspot_stats_t st;
	hotspot_view_t v;
	unsigned nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 38);

	start(MMDVM_MODE_BIT_NXDN);
	hotspot_set_guard(0, 600, 1, 50, 4);		// the bucket: 4 s keyed; 1 % of it is 40 ms keyed
	unsigned fed = 0;

	do {						// fill it to 82 %; what is queued and the hang add some 15 %
		to_modem(frames[fed++ % nf]);
		run(80);
		hotspot_get_view(&v);
	} while (v.duty_fill < 82 && fed < 60);
	do {
		run(5);
		hotspot_get_view(&v);
	} while (prov[0].on);
	while (v.duty_fill > 97) {			// at most 3 % left (120 ms keyed) of the 200 ms lead-in
		run(5);
		hotspot_get_view(&v);
	}
	hotspot_get_stats(&st);
	CHECK(st.guard_duty_trips == 0 && !v.cooling && !prov[0].on);
	uint32_t keyups = prov[0].keyups, c0 = prov[0].cap_n;

	for (unsigned i = 0; i < 3; i++) {
		to_modem(frames[i]);			// the prebuffer: keys up now
	}
	run(400);
	hotspot_get_stats(&st);
	hotspot_get_view(&v);
	CHECK(st.guard_duty_trips == 1 && v.cooling && prov[0].keyups == keyups + 1 && !prov[0].on);
	uint32_t cut = prov[0].cap_n - c0;
	bool fill_only = true;

	for (uint32_t i = c0; i < prov[0].cap_n; i++) {
		fill_only = fill_only && (prov[0].cap[i] == 0x5F);
	}
	// cut in the lead-in (120 bytes): nothing but the reference pattern went out, at least a chunk of it
	CHECK(fill_only && cut >= 18 && cut < 120);

	do {
		run(50);
		hotspot_get_view(&v);
	} while (v.cooling && (prov[0].cap_n - c0) < CAPTURE / 2);
	CHECK(!v.cooling);
	uint32_t c1 = prov[0].cap_n;

	nf = make_call(FAR_UNIT, FAR_GROUP, FAR_RAN, 1);
	for (unsigned i = 0; i < nf; i++) {
		to_modem(frames[i]);
		run(80);
	}
	run(1000);
	int at = find(&prov[0], frames[0], NXDN_FRAME_BYTES, c1);
	bool lead = at >= 0;

	for (int i = (int)c1; at >= 3 && i < at - 3; i++) {
		lead = lead && (prov[0].cap[i] == 0x5F);
	}
	CHECK(prov[0].keyups == keyups + 2 && lead && at - (int)c1 >= 120);
	CHECK(at >= 3 && prov[0].cap[at - 3] == 0x57 && prov[0].cap[at - 2] == 0x75 && prov[0].cap[at - 1] == 0xFD);
	hotspot_set_guard(0, 0, 0, 0, 0);
}

// With the hotspot stopped, nothing is held: the session closes and the radio is left; a new session takes it again
static void test_end(void)
{
	start(MMDVM_MODE_BIT_NXDN);
	CHECK(hotspot_nxdn_on() && prov[0].open);
	leaves = 0;
	mmdvm_end();
	CHECK(!hotspot_nxdn_on() && !prov[0].open && leaves == 1 && !hotspot_running());
	start(MMDVM_MODE_BIT_NXDN);
	CHECK(hotspot_nxdn_on() && prov[0].open && hotspot_running());
}

// ---- Calls before, under and after TX inhibit (hotspotInhibitCases.h) ----

#define INHIBIT_PERIOD_MS 80
#define INHIBIT_RING HOTSPOT_NXDN_RING
static void inhibit_start(void) { start(MMDVM_MODE_BIT_NXDN); }
static unsigned inhibit_make(int caller) { return make_call((uint16_t)(FAR_UNIT + caller), FAR_GROUP, FAR_RAN, 10); }
static void inhibit_send(unsigned k) { to_modem(frames[k]); }
static bool inhibit_refused(void) { bool r = answered(MMDVM_NXDN_DATA); out_count = 0; return r; }
#include "hotspotInhibitCases.h"

int main(void)
{
	test_inhibit_mixed();
	test_setup();
	test_net_call();
	test_doubled();
	test_uplink();
	test_dmr_and_nxdn();
	test_noise();
	test_late_entry();
	test_screen();
	test_sfr_coexists();
#ifdef HSNX_REAL_SFR
	test_sfr_real();
#endif
	test_guard_key_limit();
	test_guard_duty();
	test_guard_mid_keyup();
	test_end();
	if (failures == 0) {
		printf("hotspotNxdnTest: all passed\n");
	}
	return failures != 0;
}
