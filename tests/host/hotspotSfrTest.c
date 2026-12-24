// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Host test of the MMDVM hotspot's SFR mode (core/hotspot/hotspotSfr.c on core/dmr/sfrRunner.c and core/dmr/sfr.c),
// through the MMDVM protocol (mmdvm.c) and the hotspot engine (hotspot.c), against the simulated DMR modem: the
// trigger (duplex, RX = TX), the version suffix, the status bytes, an RF call repeated on the outbound slot and sent
// up as DMR_DATA1, a network stream on the outbound slot, RF priority (NAK 6, status 0x80), own echo, late entry,
// command 0xD5, DMR_ABORT, and back to simplex. docs/spec/mmdvm-protocol.md 6, docs/spec/sfr.md.
#include <stdio.h>
#include <string.h>
#include "hotspot/mmdvm.h"
#include "hotspot/hotspot.h"
#include "hotspot/hotspotSfr.h"
#include "hotspot/dmrDataFrame.h"
#include "dmr/dmrData.h"
#include "dmr/fec/dmrFec.h"
#include "dmr/call/dmr_lc.h"
#include "dmr/ambe/ambeFec.h"
#include "sim/dmr_sim_modem.h"
#if CONFIG_HOTSPOT_SPLIT
#include "hotspot/hotspotSplit.h"
#define SUITE "hotspotSfrTestSplit"
#else
#define SUITE "hotspotSfrTest"
#endif

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- Frames to the host ----

#define MAX_OUT 1024
static struct { uint8_t b[MMDVM_FRAME_MAX]; size_t len; } out[MAX_OUT];
static int out_count;

static void io_write(const uint8_t *buf, size_t len)
{
	if (out_count < MAX_OUT) {
		memcpy(out[out_count].b, buf, len);
		out[out_count].len = len;
		out_count++;
	}
}

static const mmdvm_io_t io = { .write = io_write, .description = "RadioFoundry Test 0123abcd" };

static bool r_enter(uint32_t rx) { (void)rx; return true; }
static bool r_set_freq(uint32_t rx, uint32_t tx) { (void)rx; (void)tx; return true; }
static void r_leave(void) {}
static uint32_t press = 1;	// the radio's mark: 0 while TX inhibit is on, a new one after it
static unsigned press_off_at;	// TX inhibit comes on at this read of the mark from now (0: it doesn't)
static uint32_t off_keyups;	// ... the key-ups made before it
static uint32_t r_press_mark(void)
{
	if (press_off_at != 0 && --press_off_at == 0) {
		press = 0;
		off_keyups = sim.tx_begins;
	}
	return press;
}
static const hotspot_radio_ops_t radio_ops = { .enter = r_enter, .set_freq = r_set_freq, .leave = r_leave,
	.press_mark = r_press_mark };

static uint32_t now = 1000;

static void host(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	uint8_t f[MMDVM_FRAME_MAX];

	f[0] = 0xE0;
	f[1] = (uint8_t)(len + 3);
	f[2] = cmd;
	if (len) {
		memcpy(f + 3, payload, len);
	}
	mmdvm_frame(f, (uint16_t)(len + 3), now);
}

// One 30 ms slot of the simulated modem, then the host link's poll
static void slot(void)
{
	sim_slot();
	now += 30;
	mmdvm_poll(now);
}

static void slots(int n)
{
	while (n-- > 0) {
		slot();
	}
}

static const uint8_t *last_out(uint8_t cmd)
{
	for (int i = out_count - 1; i >= 0; i--) {
		if (out[i].b[2] == cmd) {
			return out[i].b;
		}
	}
	return NULL;
}

static int count_out(uint8_t cmd, int from)
{
	int n = 0;

	for (int i = from; i < out_count; i++) {
		n += out[i].b[2] == cmd;
	}
	return n;
}

static bool reply(uint8_t kind, uint8_t cmd, int from)
{
	for (int i = from; i < out_count; i++) {
		if ((out[i].b[2] == kind) && (out[i].b[3] == cmd)) {
			return true;
		}
	}
	return false;
}

static int nak_reason(uint8_t cmd, int from)
{
	for (int i = from; i < out_count; i++) {
		if ((out[i].b[2] == MMDVM_NAK) && (out[i].b[3] == cmd)) {
			return out[i].b[4];
		}
	}
	return -1;
}

static void configure(bool simplex, uint8_t cc)
{
	uint8_t p[23] = { simplex ? 0x80 : 0x00, 0x02, 10, MMDVM_MODE_DMR, 128, 128, cc, 0, 128, 0, 128 };

	host(MMDVM_SET_CONFIG, p, sizeof(p));
}

static void set_freq(uint32_t rx, uint32_t tx)
{
	uint8_t p[17] = { 0 };

	for (int i = 0; i < 4; i++) {
		p[1 + i] = (uint8_t)(rx >> (8 * i));
		p[5 + i] = (uint8_t)(tx >> (8 * i));
	}
	p[9] = 255;
	host(MMDVM_SET_FREQ, p, sizeof(p));
}

static const uint8_t *status(void)
{
	host(MMDVM_GET_STATUS, NULL, 0);
	return last_out(MMDVM_GET_STATUS);
}

static const uint8_t LC1[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x09, 0x98, 0x7C, 0x11 };	// TG 9 from 9993233
static const uint8_t LC2[9] = { 0x00, 0x00, 0x00, 0x00, 0x00, 0x5B, 0x98, 0x7C, 0x12 };	// TG 91 from 9993234

static void reset_world(void)
{
	sim_reset();
	out_count = 0;
	now = 1000;
	hotspot_init(&sim_modem, mmdvm_send);
	hotspot_set_radio(&radio_ops);
	mmdvm_init(&io);
	hotspot_sfr_init();
#if CONFIG_HOTSPOT_SPLIT
	hotspot_split_init();	// hotspotSfrTestSplit: the same suite with the split duplex extension registered
#endif
}

// SFR on: duplex, RX = TX, color code 1
static void sfr_on_hang(uint8_t hang_index)
{
	sfrChannelSettings_t settings = { .hangIndex = hang_index };

	reset_world();
	hotspot_sfr_set_settings(&settings, 0);
	host(MMDVM_GET_VERSION, NULL, 0);	// takes the modem
	configure(false, 1);
	set_freq(438500000, 438500000);
	slots(2);
}

static void sfr_on(void)
{
	sfr_on_hang(0);
}

// ---- Bursts heard ----

static void rx_lc(uint8_t kind, const uint8_t *lc, int8_t ts, uint8_t sync)
{
	dmr_burst_t b;

	memset(&b, 0, sizeof(b));
	b.kind = kind;
	b.sync = sync;
	b.cc = 1;
	b.ts = ts;
	b.crc_ok = true;
	b.in_step = true;
	b.lc_valid = true;
	b.len = 12;
	b.rssi_dbm = -80;
	dmr_lc_encode_full(lc, (kind == DMR_BURST_VOICE_LC_HEADER) ? DMR_RS_MASK_VOICE_HEADER : DMR_RS_MASK_TERMINATOR,
			   b.payload);
	memcpy(b.lc, lc, 9);
	sim_rx(&b);
}

static const uint8_t *voice_payload;	// the voice bursts' payload, NULL = a pattern from the seed

static void rx_voice_cc(uint8_t index, uint8_t seed, const uint8_t *lc_at_f, int8_t ts, uint8_t cc)
{
	dmr_burst_t b;

	memset(&b, 0, sizeof(b));
	b.kind = DMR_BURST_VOICE;
	b.voice_index = index;
	b.sync = (index == 0) ? DMR_SYNC_TS1 : DMR_SYNC_NONE;
	b.cc = cc;
	b.ts = ts;
	b.crc_ok = true;
	b.in_step = true;
	b.len = DMR_VOICE_BYTES;
	b.rssi_dbm = -80;
	for (int i = 0; i < DMR_VOICE_BYTES; i++) {
		b.payload[i] = voice_payload != NULL ? voice_payload[i] : (uint8_t)(seed + i);
	}
	if ((index == 5) && (lc_at_f != NULL)) {
		b.lc_valid = true;
		memcpy(b.lc, lc_at_f, 9);
	}
	sim_rx(&b);
}

static void rx_voice(uint8_t index, uint8_t seed, const uint8_t *lc_at_f, int8_t ts)
{
	rx_voice_cc(index, seed, lc_at_f, ts, 1);
}

// The burst heard, then the 60 ms until the next one on the inbound slot
static void rx_then_wait(void)
{
	slots(2);
}

static int air_find(uint8_t kind, uint8_t sync, unsigned from)
{
	for (unsigned i = from; i < sim.air_count; i++) {
		if ((sim.air[i].kind == kind) && (sim.air[i].sync == sync)) {
			return (int)i;
		}
	}
	return -1;
}

static int air_count_kind(uint8_t kind, unsigned from)
{
	int n = 0;

	for (unsigned i = from; i < sim.air_count; i++) {
		n += sim.air[i].kind == kind;
	}
	return n;
}

// ---- Frames from the host ----

static void lc_frame(uint8_t dt, const uint8_t *lc, uint8_t *frame)
{
	dmrBurst_t b;

	memset(frame, 0, 33);
	b.dataType = dt;
	b.length = 12;
	b.flags = 0;
	dmr_lc_encode_full(lc, (dt == DMR_TYPE_VOICE_LC_HEADER) ? DMR_RS_MASK_VOICE_HEADER : DMR_RS_MASK_TERMINATOR, b.payload);
	dmrDataBurstToFrame(&b, 1, frame);
}

static void net_lc(uint8_t cmd, uint8_t dt, const uint8_t *lc)
{
	uint8_t p[34];

	p[0] = (uint8_t)(MMDVM_DMR_SYNC_DATA | dt);
	lc_frame(dt, lc, p + 1);
	host(cmd, p, sizeof(p));
}

static void net_voice(uint8_t cmd, uint8_t index, uint8_t seed)
{
	uint8_t p[34];

	memset(p, 0, sizeof(p));
	p[0] = (index == 0) ? MMDVM_DMR_SYNC_AUDIO : index;
	for (int i = 1; i < 34; i++) {
		p[i] = (uint8_t)(seed + i);
	}
	host(cmd, p, sizeof(p));
}

// ---- Tests ----

static void test_trigger(void)
{
	char d[128];
	const uint8_t *v, *st;

	reset_world();
	host(MMDVM_GET_VERSION, NULL, 0);
	v = last_out(MMDVM_GET_VERSION);
	CHECK(v != NULL);
	memset(d, 0, sizeof(d));
	memcpy(d, v + 4, (size_t)(v[1] - 4));
	CHECK(strstr(d, "RadioFoundry Test 0123abcd SFR TS1>TS2 TS") != NULL);	// announced, on or not (6.1)

	// Simplex: no SFR, no extra status bytes, DATA1 refused
	configure(true, 1);
	set_freq(438500000, 438500000);
	slots(2);
	CHECK(!hotspot_alt_active());
	st = status();
	CHECK(st && st[1] == 13 && (st[5] & MMDVM_STATUS_INBOUND_BUSY) == 0);
	int o = out_count;
	net_lc(MMDVM_DMR_DATA1, DMR_TYPE_VOICE_LC_HEADER, LC1);
	CHECK(nak_reason(MMDVM_DMR_DATA1, o) == MMDVM_NAK_WRONG_MODE);

	// Duplex with RX != TX: not SFR either
	configure(false, 1);
	set_freq(438500000, 430500000);
	CHECK(!hotspot_alt_active());

	// Duplex and RX = TX, either order (gotchas 8.12)
	set_freq(438500000, 438500000);
	CHECK(hotspot_alt_active());
	st = status();
	CHECK(st && st[1] == 13 + HOTSPOT_SFR_STATUS_EXTRA);
	CHECK(st && st[7] == SFR_QUEUE_SIZE && st[8] == SFR_QUEUE_SIZE);	// both carry the outbound slot's space
	CHECK(st && st[13 + 47] == 0xFF && st[13 + 23] == 0xFF);		// raw area -1, reg12 the driver's

	CHECK(sim.split_ons >= 1 && sim.split_offs == 0);	// asked for a second transmitter (sfr.md 3 item 7): none
	CHECK(!sim.split);

	// Back to simplex: off
	configure(true, 1);
	CHECK(!hotspot_alt_active());
	CHECK(sim.split_offs == 0);	// never on: nothing to turn off
	st = status();
	CHECK(st && st[1] == 13);
	configure(false, 1);
	CHECK(hotspot_alt_active());

	// With a second transmitter: on while the role runs, off at its end
	sim.split_offer = true;
	configure(true, 1);
	configure(false, 1);
	CHECK(hotspot_alt_active() && sim.split);
	configure(true, 1);
	CHECK(!sim.split && sim.split_offs >= 1);
	configure(false, 1);
	CHECK(sim.split);

	// The session's end turns it off; a new session starts in simplex
	mmdvm_end();
	CHECK(!hotspot_alt_active());
	CHECK(!sim.split);
	sim.split_offer = false;
	host(MMDVM_GET_VERSION, NULL, 0);
	slots(2);
	CHECK(hotspot_running() && !hotspot_alt_active());
}

static void test_rf_call(void)
{
	const uint8_t *st;
	int o;

	sfr_on();
	CHECK(hotspot_alt_active());
	o = out_count;
	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	slot();
	st = status();
	CHECK(st && (st[5] & MMDVM_STATUS_INBOUND_BUSY));	// an inbound call is being repeated
	CHECK(st && (st[5] & MMDVM_STATUS_TX));
	slot();
	for (int k = 0; k < 3; k++) {	// the rest of the header run: identical copies, not our echo
		rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
		rx_then_wait();
	}
	uint32_t rx_e_slot = 0;
	for (int sf = 0; sf < 2; sf++) {
		for (uint8_t i = 0; i < 6; i++) {
			if (sf == 1 && i == 3) {
				slots(2);	// voice D lost on the inbound slot: a gap in the call
				continue;
			}
			if (sf == 1 && i == 4) {
				rx_e_slot = sim.slot;
			}
			rx_voice_cc(i, (uint8_t)(0x10 * sf + i), LC1, 1, sf == 0 && i == 2 ? 9 : 1);
			rx_then_wait();
		}
	}
	rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);
	rx_then_wait();
	unsigned in_call = sim.air_count;
	rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);	// the second terminator: not repeated again
	slots(6);

	// Up as DMR_DATA1 (inbound TS1): header, 11 voice, terminators, never on DATA2
	CHECK(count_out(MMDVM_DMR_DATA1, o) >= 13);
	CHECK(count_out(MMDVM_DMR_DATA2, o) == 0);
	for (int i = o; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_DMR_DATA1) {
			uint8_t info[12], lc[9];

			CHECK(out[i].b[3] == (MMDVM_DMR_SYNC_DATA | DMR_TYPE_VOICE_LC_HEADER));
			dmrFecBptcDecode(out[i].b + 4, info);
			CHECK(dmr_lc_decode_full(info, DMR_RS_MASK_VOICE_HEADER, lc) >= 0 && memcmp(lc, LC1, 9) == 0);
			break;
		}
	}
	CHECK(count_out(MMDVM_DMR_LOST1, o) == 0);

	// Repeated on the outbound slot: aligned to the call, TS2 sync, the header from its LC, the voice in order
	CHECK(sim.first_timing == DMR_TIMING_ALIGNED && sim.first_ts == 2);
	CHECK(sim.tx_listens == sim.tx_begins);	// the inbound slot heard between our bursts (sfr.md 3 item 1)
	int h = air_find(DMR_BURST_VOICE_LC_HEADER, DMR_SYNC_TS2, 0);
	CHECK(h >= 0 && sim.air[h].host_crc && memcmp(sim.air[h].payload, LC1, 9) == 0);
	CHECK(air_count_kind(DMR_BURST_VOICE_LC_HEADER, 0) == 4);	// the whole header run
	// After the gap, E takes a placeholder's slot: on air at our first slot after it, not behind the placeholders
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE && sim.air[i].payload[0] == 0x14) {
			CHECK(sim.air[i].slot - rx_e_slot <= 2);
		}
	}
	CHECK(sim.fills >= 1);
	CHECK(air_count_kind(DMR_BURST_VOICE, 0) == 11);
	int n = 0;
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE) {
			n += n == 9;	// the lost D of the second superframe
			CHECK(sim.air[i].voice_index == n % 6 && sim.air[i].payload[0] == (uint8_t)(0x10 * (n / 6) + n % 6));
			CHECK(sim.air[i].sync == DMR_SYNC_TS2);
			n++;
		}
	}
	// The gap and the slots before the repeat started stay empty (received), never an idle burst (gotchas 14.4)
	CHECK(air_count_kind(DMR_BURST_IDLE, 0) == 0 || air_find(DMR_BURST_IDLE, DMR_SYNC_TS2, 0) >= (int)in_call);
	CHECK(sim.empty_slots >= 1);
	CHECK(sim.emb_lc_set && memcmp(sim.emb_lc, LC1, 9) == 0);
	CHECK(air_count_kind(DMR_BURST_TERMINATOR_LC, 0) == 1);
	st = status();
	CHECK(st && (st[5] & MMDVM_STATUS_INBOUND_BUSY) == 0);	// busy ends with the terminator repeated, not the hang
	CHECK(st && (st[13 + 11] & 0x01));			// still keyed: the hang

	// The hang (1 s) with idle bursts, then unkeyed
	slots(40);
	CHECK(air_count_kind(DMR_BURST_IDLE, 0) > 10);
	CHECK(!sim.tx_active && !hotspot_transmitting());
	hotspot_sfr_view_t v;
	hotspot_sfr_get_view(&v);
	CHECK(v.on && !v.keyed && v.stats.rx_repeated == 16 && v.stats.up_lost == 0 && v.stats.tx_gaps >= 1);
}

static void test_net_stream(void)
{
	int o;

	sfr_on();
	o = out_count;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	for (uint8_t i = 0; i < 6; i++) {
		net_voice(MMDVM_DMR_DATA2, i, (uint8_t)(0x40 + i));
		slot();
	}
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);	// a repeat: ACKed and dropped
	CHECK(count_out(MMDVM_ACK, o) == 9 && nak_reason(MMDVM_DMR_DATA2, o) < 0);
	slots(30);
	CHECK(sim.first_timing == DMR_TIMING_OWN && sim.first_ts == 2);	// nothing heard: our own slot clock
	int h = air_find(DMR_BURST_VOICE_LC_HEADER, DMR_SYNC_TS2, 0);
	CHECK(h >= 0 && memcmp(sim.air[h].payload, LC2, 9) == 0);
	CHECK(air_count_kind(DMR_BURST_VOICE, 0) == 6 && air_count_kind(DMR_BURST_TERMINATOR_LC, 0) == 1);
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE && sim.air[i].voice_index == 2) {
			uint8_t frame[33], voice[27];

			for (int k = 0; k < 33; k++) {
				frame[k] = (uint8_t)(0x42 + k + 1);
			}
			hotspot_frame_voice(frame, voice);
			CHECK(memcmp(sim.air[i].payload, voice, 27) == 0);
		}
	}
	CHECK(count_out(MMDVM_DMR_DATA1, o) == 0);	// our own traffic never goes up

	// DATA1 is taken too (both offsets carry the outbound space)
	o = out_count;
	net_lc(MMDVM_DMR_DATA1, DMR_TYPE_VOICE_LC_HEADER, LC2);
	CHECK(reply(MMDVM_ACK, MMDVM_DMR_DATA1, o));
	o = out_count;
	host(MMDVM_DMR_ABORT, NULL, 0);
	CHECK(reply(MMDVM_ACK, MMDVM_DMR_ABORT, o));
	CHECK(status()[8] == SFR_QUEUE_SIZE);
	slots(60);
}

// The transmit guard (docs/spec/mmdvm-protocol.md 2.15) holds the SFR too: a stream from the host longer than
// max_key_s is cut off, the SFR stops for the cool-down (host frames NAKed with 2), then it is back
static void test_guard(void)
{
	hotspot_stats_t st;
	int o = 0, n = 0;

	sfr_on();
	hotspot_set_guard(0, 2, 1, 0, 0);
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	for (; n < 200; n++) {		// 6 s of slots, a voice frame every other one
		if ((n & 1) == 0) {
			o = out_count;
			net_voice(MMDVM_DMR_DATA2, (uint8_t)((n / 2) % 6), (uint8_t)n);
		}
		slot();
		hotspot_get_stats(&st);
		if (st.guard_trips > 0) {
			break;
		}
	}
	CHECK(st.guard_trips == 1 && n >= 60 && n <= 75);	// about 2 s (66 slots) after the first key-up
	CHECK(!hotspot_alt_active() && !hotspot_transmitting());
	o = out_count;
	net_voice(MMDVM_DMR_DATA2, 0, 1);
	CHECK(nak_reason(MMDVM_DMR_DATA2, o) == MMDVM_NAK_WRONG_MODE);
	slots(10);
	CHECK(!hotspot_alt_active());			// still cooling: the SFR stays off
	// a retune or a new SET_CONFIG in the cool-down (config_changed) turns it on no sooner, and nothing says
	// otherwise: no repeat in the TX interrupt, DMR frames NAKed, no space in either slot
	set_freq(438500000, 438500000);
	configure(false, 1);
	slots(1);
	CHECK(!hotspot_alt_active() && !hotspot_sfr_repeating());
	o = out_count;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	CHECK(nak_reason(MMDVM_DMR_DATA2, o) == MMDVM_NAK_WRONG_MODE);
	CHECK(status()[7] == 0 && status()[8] == 0);
	slots(9);
	CHECK(!hotspot_alt_active());
	slots(20);
	CHECK(hotspot_alt_active());			// 1.2 s on: the SFR is back
	o = out_count;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	CHECK(reply(MMDVM_ACK, MMDVM_DMR_DATA2, o));
	host(MMDVM_DMR_ABORT, NULL, 0);
	slots(60);
	hotspot_set_guard(0, 0, 0, 0, 0);
}

static void test_rf_priority(void)
{
	int o;

	sfr_on();
	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	slot();
	o = out_count;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	CHECK(nak_reason(MMDVM_DMR_DATA2, o) == MMDVM_NAK_RF_BUSY);
	slot();
	for (uint8_t i = 0; i < 6; i++) {
		rx_voice(i, i, LC1, 1);
		rx_then_wait();
	}
	rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);
	slots(6);
	// The terminator repeated: a new stream from the host is taken (it goes out in the hang)
	o = out_count;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	CHECK(reply(MMDVM_ACK, MMDVM_DMR_DATA2, o));
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
	slots(6);
	int h = -1;
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE_LC_HEADER && memcmp(sim.air[i].payload, LC2, 9) == 0) {
			h = (int)i;
		}
	}
	CHECK(h >= 0);
	CHECK(sim.tx_begins == 1);	// one transmission: the stream went out in the repeat's hang
	slots(60);
}

// A call of silence (the SDR bench's test call): every superframe's burst B is the same as the last one's. At the
// 90 ms repeat latency our copy is out of the echo window when the next one arrives; a modem without tx_fill repeated
// 210 ms late and dropped 3 of them as our echo (HIL 2026-10-16)
static void silent_call(void)
{
	hotspot_sfr_view_t v;
	int o = out_count;

	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	rx_then_wait();
	for (int sf = 0; sf < 3; sf++) {
		for (uint8_t i = 0; i < 6; i++) {
			rx_voice(i, 0x20, LC1, 1);
			rx_then_wait();
		}
	}
	// The terminator heard while keyed with its RS bytes garbled and the chip's flag set (gotchas 14.1): rebuilt
	dmr_burst_t t;
	memset(&t, 0, sizeof(t));
	t.kind = DMR_BURST_TERMINATOR_LC;
	t.sync = DMR_SYNC_TS1;
	t.cc = 1;
	t.ts = 1;
	t.in_step = true;
	t.len = 12;
	dmr_lc_encode_full(LC1, DMR_RS_MASK_TERMINATOR, t.payload);
	t.payload[10] ^= 0x5A;
	memcpy(t.lc, t.payload, 9);
	sim_rx(&t);
	slots(6);
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_bad_crc == 0 && v.stats.rx_lc_rebuilt == 1);
	CHECK(air_count_kind(DMR_BURST_TERMINATOR_LC, 0) == 1);
	CHECK(v.stats.rx_echo == 0);
	CHECK(v.stats.rx_repeated == 20);
	CHECK(count_out(MMDVM_DMR_DATA1, o) == 20);	// the terminator too
	CHECK(air_count_kind(DMR_BURST_VOICE, 0) == 18);
	slots(60);
}

static void test_keyed_voice_rejoin(void)
{
	hotspot_sfr_view_t v;
	uint32_t cc0, repeated0;

	// A wrong color code is not accepted without a keyed call.
	sfr_on();
	hotspot_sfr_get_view(&v);
	CHECK(!v.keyed);
	cc0 = v.stats.rx_ignored_cc;
	repeated0 = v.stats.rx_repeated;
	rx_voice_cc(0, 0x50, NULL, 1, 2);
	rx_then_wait();
	rx_voice_cc(1, 0x51, NULL, 1, 2);
	rx_then_wait();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_repeated == repeated0);
	CHECK(v.stats.rx_ignored_cc == cc0 + 1);

	// The chip can leave voice RAM stale for 600 ms while keyed. Fresh A then B rejoins the known RF call even
	// when its reported EMB color code is wrong.
	sfr_on();
	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	slots(20);
	hotspot_sfr_get_view(&v);
	CHECK(v.keyed);
	cc0 = v.stats.rx_ignored_cc;
	repeated0 = v.stats.rx_repeated;
	rx_voice_cc(0, 0x60, NULL, 1, 2);
	rx_then_wait();
	rx_voice_cc(1, 0x61, NULL, 1, 2);
	rx_then_wait();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_repeated == repeated0 + 1);
	CHECK(v.stats.rx_ignored_cc == cc0);

	// The keyed exception is bounded: a wrong color code more than two seconds after the RF call stays ignored.
	sfr_on_hang(2);	// four-second hang keeps the runner keyed past the exception window
	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	slots(67);
	hotspot_sfr_get_view(&v);
	CHECK(v.keyed);
	cc0 = v.stats.rx_ignored_cc;
	repeated0 = v.stats.rx_repeated;
	rx_voice_cc(0, 0x70, NULL, 1, 2);
	rx_then_wait();
	rx_voice_cc(1, 0x71, NULL, 1, 2);
	rx_then_wait();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_repeated == repeated0);
	CHECK(v.stats.rx_ignored_cc == cc0 + 1);
}

static void test_silent_call(void)
{
	sfr_on();
	silent_call();
}

// The same call repeated by a second transmitter (tx_split) without tx_fill: the copy goes out 210 ms late, inside the
// echo window. The receiving chip doesn't send, so it reports nothing of ours: no echo check (HIL: a
// repeat through a second SoC dropped superframes 2 and 3 as our echo)
static void test_silent_call_split(void)
{
	reset_world();
	sim.split_offer = true;
	sim.no_fill = true;
	host(MMDVM_GET_VERSION, NULL, 0);
	configure(false, 1);
	set_freq(438500000, 438500000);
	slots(2);
	CHECK(sim.split);
	silent_call();
	sim.split_offer = false;
	sim.no_fill = false;
}

// A split given up while on (the other SoC never ready): the repeat goes out on this modem again, so its own burst
// reported back as heard is an echo once more and is dropped, not repeated (review of the second-transmitter split)
static void test_split_lost_echo(void)
{
	hotspot_sfr_view_t v;

	reset_world();
	sim.split_offer = true;
	host(MMDVM_GET_VERSION, NULL, 0);
	configure(false, 1);
	set_freq(438500000, 438500000);
	slots(2);
	CHECK(sim.split);
	sim.split_lost = true;
	rx_voice(0, 0x80, NULL, 1);
	rx_then_wait();
	for (uint8_t i = 1; i < 6; i++) {
		rx_voice(i, (uint8_t)(0x80 + i), LC1, 1);
		rx_then_wait();
	}
	unsigned last_voice = sim.air_count;
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE) {
			last_voice = i;
		}
	}
	CHECK(last_voice < sim.air_count);
	dmr_burst_t b;
	memset(&b, 0, sizeof(b));
	b.kind = DMR_BURST_VOICE;
	b.voice_index = sim.air[last_voice].voice_index;
	b.cc = 1;
	b.len = DMR_VOICE_BYTES;
	memcpy(b.payload, sim.air[last_voice].payload, DMR_VOICE_BYTES);
	hotspot_sfr_get_view(&v);
	uint32_t echo0 = v.stats.rx_echo;
	sim_rx(&b);
	slot();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_echo == echo0 + 1);
	CHECK(!v.stats.tx_split);	// the view no longer shows the split
	sim.split_offer = false;
	sim.split_lost = false;
}

static void test_echo_and_late_entry(void)
{
	hotspot_sfr_view_t v;
	dmr_burst_t b;
	int o;

	sfr_on();
	// A lone voice A outside a call: noise, not repeated, nothing up
	o = out_count;
	rx_voice(0, 0x70, NULL, 1);
	slots(6);
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_late_held == 1 && v.stats.rx_repeated == 0 && sim.tx_begins == 0);
	CHECK(count_out(MMDVM_DMR_DATA1, o) == 0);

	// A, then B 60 ms later: the call starts with B; once F gives the LC, a header made from it goes up first
	rx_voice(0, 0x80, NULL, 1);
	rx_then_wait();
	for (uint8_t i = 1; i < 6; i++) {
		rx_voice(i, (uint8_t)(0x80 + i), LC1, 1);
		rx_then_wait();
	}
	rx_voice(0, 0x90, NULL, 1);
	rx_then_wait();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_repeated >= 5 && sim.tx_begins == 1);
	int first = -1;
	for (int i = o; i < out_count; i++) {
		if (out[i].b[2] == MMDVM_DMR_DATA1) {
			first = i;
			break;
		}
	}
	CHECK(first >= 0 && out[first].b[3] == (MMDVM_DMR_SYNC_DATA | DMR_TYPE_VOICE_LC_HEADER));

	// Our own burst reported back as heard (the chip does, in an empty inbound slot): dropped
	unsigned last_voice = 0;
	for (unsigned i = 0; i < sim.air_count; i++) {
		if (sim.air[i].kind == DMR_BURST_VOICE) {
			last_voice = i;
		}
	}
	memset(&b, 0, sizeof(b));
	b.kind = DMR_BURST_VOICE;
	b.voice_index = sim.air[last_voice].voice_index;
	b.cc = 1;
	b.len = DMR_VOICE_BYTES;
	memcpy(b.payload, sim.air[last_voice].payload, DMR_VOICE_BYTES);
	uint32_t echo0 = v.stats.rx_echo;
	sim_rx(&b);
	slot();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_echo == echo0 + 1);

	// A burst on the outbound slot (ts 2) is never repeated
	uint32_t slot0 = v.stats.rx_ignored_slot;
	rx_voice(1, 0x33, NULL, 2);
	slot();
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_ignored_slot == slot0 + 1);

	// Lost without its terminator: DMR_LOST1 after 300 ms
	o = out_count;
	slots(14);
	CHECK(count_out(MMDVM_DMR_LOST1, o) == 1);
	slots(60);
}

static void test_vendor(void)
{
	const uint8_t *v;
	char d[128];
	int o;
	uint8_t p[7] = { 0x00, SFR_FRAMING_MS, 0x00, 0x20, 0x00, 0x00, 0x40 };

	sfr_on();
	o = out_count;
	host(MMDVM_RFOUNDRY_SFR_DEBUG, p, 1);
	CHECK(nak_reason(MMDVM_RFOUNDRY_SFR_DEBUG, o) == MMDVM_NAK_INVALID);
	o = out_count;
	host(MMDVM_RFOUNDRY_SFR_DEBUG, p, 7);
	CHECK(reply(MMDVM_ACK, MMDVM_RFOUNDRY_SFR_DEBUG, o));
	host(MMDVM_GET_VERSION, NULL, 0);
	v = last_out(MMDVM_GET_VERSION);
	memset(d, 0, sizeof(d));
	memcpy(d, v + 4, (size_t)(v[1] - 4));
	CHECK(strstr(d, " SFR TS1>TS2 MS") != NULL);
	const uint8_t *st = status();
	CHECK(st[13 + 23] == 0x20 && st[13 + 94] == 0x40);
	CHECK(hotspot_alt_active());

	// MS framing: the outbound bursts carry MS sync
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
	slots(8);
	CHECK(air_find(DMR_BURST_VOICE_LC_HEADER, DMR_SYNC_MS, 0) >= 0);
	slots(60);
}

// The idle beacon (dmr-roaming.md 7): off by default; on, idle bursts on the outbound slot for its duration every
// interval while nothing is repeated, and a call heard during one is repeated as usual
static void test_beacon(void)
{
	hotspot_sfr_view_t v;

	sfr_on();
	slots(400);	// 12 s
	hotspot_sfr_get_view(&v);
	CHECK(v.on && v.stats.tx_beacons == 0 && v.stats.tx_starts == 0);	// off: nothing keyed

	hotspot_sfr_set_beacon(10, 2);
	configure(true, 1);	// simplex and back: SFR mode starts again and takes the beacon
	configure(false, 1);
	CHECK(hotspot_alt_active());
	int keyed_slots = 0, first = -1, last = -1;
	for (int i = 0; i < 1100; i++) {	// 33 s
		slot();
		hotspot_sfr_get_view(&v);
		if (v.keyed) {
			keyed_slots++;
			if (first < 0) {
				first = i;
			}
			last = i;
		}
	}
	CHECK(v.stats.tx_beacons == 3 && v.stats.tx_starts == 3);
	CHECK(first >= 320 && first <= 340);			// the first one 10 s after the start
	CHECK(last >= 960 && last <= 1080);
	CHECK(keyed_slots >= 3 * 60 && keyed_slots <= 3 * 75);	// 2 s each (66 slots), plus the modem's drain
	CHECK(v.stats.tx_idle >= 3 * 30 && v.stats.tx_bursts == 0);	// idle bursts only (every other slot)
	hotspot_sfr_set_beacon(0, 2);
}

// The repeated voice's AMBE FEC as heard (sfr.rx_fec): a clean frame, one with 2 bit errors in C0, one whose C0 has 4
// (detected, lost). The bits go out as heard
static void test_rx_fec(void)
{
	uint8_t payload[DMR_VOICE_BYTES], bits[AMBE_PARAM_BITS];
	hotspot_sfr_view_t v0, v;

	for (int i = 0; i < AMBE_PARAM_BITS; i++) {
		bits[i] = (uint8_t)((i * 7 + 3) % 5 == 0);
	}
	for (int f = 0; f < 3; f++) {
		ambeFecEncode(bits, &payload[f * AMBE_FRAME_BYTES]);
	}
	payload[9] ^= 0x88;		// frame 1: air bits 0 and 4 = C0 bits 0 and 1
	payload[18] ^= 0x88;		// frame 2: C0 bits 0-3
	payload[19] ^= 0x88;
	sfr_on();
	hotspot_sfr_get_view(&v0);
	rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
	rx_then_wait();
	voice_payload = payload;
	for (uint8_t i = 0; i < 6; i++) {
		rx_voice(i, 0, LC1, 1);
		rx_then_wait();
	}
	voice_payload = NULL;
	rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);
	slots(6);
	hotspot_sfr_get_view(&v);
	CHECK(v.stats.rx_repeated - v0.stats.rx_repeated == 8);
	CHECK(v.stats.rx_fec_frames - v0.stats.rx_fec_frames == 18);
	CHECK(v.stats.rx_fec_bits - v0.stats.rx_fec_bits == 12);
	CHECK(v.stats.rx_fec_lost - v0.stats.rx_fec_lost == 6);
	CHECK(v.stats.rx_fec_pos[0] == v0.stats.rx_fec_pos[0] && v.stats.rx_fec_pos[1] - v0.stats.rx_fec_pos[1] == 12 &&
	      v.stats.rx_fec_pos[2] == v0.stats.rx_fec_pos[2]);
	int n = 0;
	for (unsigned i = 0; i < sim.air_count; i++) {
		n += sim.air[i].kind == DMR_BURST_VOICE && memcmp(sim.air[i].payload, payload, sizeof(payload)) == 0;
	}
	CHECK(n == 6);			// repeated as heard
	slots(60);
}

// A host stream from before TX inhibit, or made under it, never keys; the next one does. One on the air goes on
static void test_inhibit(void)
{
	for (int c = 0; c < 3; c++) {
		press = 1;
		sfr_on();
		press = c == 1 ? 0 : 1;
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
		net_voice(MMDVM_DMR_DATA2, 0, 0x40);
		if (c == 2) {
			slots(4);
			CHECK(sim.tx_begins == 1);
		}
		press = 0;
		press = 2;
		for (uint8_t i = 1; i < 6; i++) {
			net_voice(MMDVM_DMR_DATA2, i, (uint8_t)(0x40 + i));
			slots(2);
		}
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
		slots(30);
		CHECK(sim.tx_begins == (c == 2 ? 1u : 0u));
		CHECK(air_count_kind(DMR_BURST_VOICE, 0) == (c == 2 ? 6 : 0));
		unsigned at = sim.air_count;
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
		for (uint8_t i = 0; i < 6; i++) {
			net_voice(MMDVM_DMR_DATA2, i, i);
			slot();
		}
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
		slots(30);
		CHECK(air_count_kind(DMR_BURST_VOICE, at) == 6);
	}
	press = 1;
}

static void fresh_call(void)
{
	unsigned at = sim.air_count, begins = sim.tx_begins;

	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	for (uint8_t i = 0; i < 6; i++) {
		net_voice(MMDVM_DMR_DATA2, i, i);
		slot();
	}
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
	slots(30);
	CHECK(sim.tx_begins == begins + 1 && air_count_kind(DMR_BURST_VOICE, at) == 6);
	CHECK(sim.air_count > at && sim.air[at].kind == DMR_BURST_VOICE_LC_HEADER);
}

// A key-up the modem refused is tried again with its burst (the host's, a repeat, a beacon). Not after TX inhibit has
// been on since, nor while it is; the host's not after DMR_ABORT. With neither it is made
static void test_inhibit_retry(void)
{
	enum { NOTHING, OFF, OFF_AND_BACK, ABORT, HOWS };

	for (int kind = 0; kind < 3; kind++) {
		for (int how = 0; how < HOWS; how++) {
			press = 1;
			sfr_on();
			if (kind == 2) {
				hotspot_sfr_set_beacon(10, 2);
				configure(true, 1);
				configure(false, 1);
			}
			sim.refuse_tx = true;
			if (kind == 0) {
				net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC1);
			} else if (kind == 1) {
				rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
			}
			for (int i = 0; i < 400 && sim.tx_begins == 0; i++) {
				slot();
			}
			CHECK(sim.tx_begins != 0);	// it waits for the next try
			if (kind == 1) {
				rx_voice(0, 0x20, NULL, 1);	// ... and more behind it in the queue
				slot();
				rx_voice(1, 0x21, NULL, 1);
				slot();
			}
			if (how == OFF || how == OFF_AND_BACK) {
				press = 0;
				if (how == OFF_AND_BACK) {
					press = 2;
				}
			} else if (how == ABORT) {
				host(MMDVM_DMR_ABORT, NULL, 0);
			}
			sim.refuse_tx = false;
			unsigned begins = sim.tx_begins;
			slots(40);
			bool goes = how == NOTHING || (how == ABORT && kind != 0);
			CHECK(sim.tx_begins == begins + (goes ? 1u : 0u));
			CHECK((sim.air_count != 0) == goes);
			press = 3;
			slots(200);		// the hang time and a beacon over
			CHECK(sim.tx_begins == begins + (goes ? 1u : 0u) || kind == 2);
			if (kind != 2) {
				fresh_call();
			}
			hotspot_sfr_set_beacon(0, 2);
		}
	}
	press = 1;
}

// TX inhibit coming on at each read of the mark on the way to the key-up: no key-up from there on
static void test_inhibit_reads(void)
{
	unsigned refused = 0, made = 0;

	for (unsigned at = 1; at <= 12; at++) {
		press = 1;
		sfr_on();
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC1);
		press_off_at = at;
		slots(60);
		CHECK(press == 0 && sim.tx_begins == off_keyups);
		refused += off_keyups == 0;
		made += off_keyups != 0;
		press = 2;
		slots(100);
		CHECK(sim.tx_begins == off_keyups);
		fresh_call();
	}
	CHECK(refused >= 2 && made >= 2);	// the poll, the last check; then on the air
	press = 1;
}

// A burst heard before or under TX inhibit and still in the event queue as it ends isn't repeated; the next one is
static void test_inhibit_event_queue(void)
{
	for (unsigned c = 0; c < 3; c++) {
		press = c == 1 ? 0 : 1;
		sfr_on();
		rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
		if (c != 2) {
			press = 2;	// before the task takes the burst; c 2: no TX inhibit
		}
		slots(20);
		CHECK(sim.tx_begins == (c == 2 ? 1u : 0u));
		if (c != 2) {
			rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
			slots(20);
			CHECK(sim.tx_begins == 1);
		}
	}
	press = 1;
}

// Bursts heard before or under TX inhibit and still in the event queue as it ends don't take the slot from a call the
// host sends now, whichever part of a call they are; heard now, they do
static void test_inhibit_heard_then_host(void)
{
	enum { HEADER, WHOLE, VOICE, DATA, PARTS };

	for (int part = 0; part < PARTS; part++) {
		for (int c = 0; c < 4; c++) {	// heard under it, before it, now; c 3: under it, and it came and went again
			press = (c == 0 || c == 3) ? 0 : 1;
			sfr_on();
			if (part == HEADER || part == WHOLE) {
				rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
			}
			if (part == WHOLE) {
				rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);
			}
			if (part == VOICE) {
				for (uint8_t i = 0; i < 6; i++) {
					rx_voice(i, (uint8_t)(0x60 + i), LC1, 1);
				}
			}
			if (part == DATA) {
				rx_lc(DMR_BURST_CSBK, LC1, 1, DMR_SYNC_TS1);
			}
			if (c == 3) {
				press = 2;
				press = 0;
				press = 3;
			} else if (c != 2) {
				press = 2;
			}
			if (c != 2) {
				fresh_call();
				CHECK(sim.tx_begins == 1 && air_count_kind(DMR_BURST_CSBK, 0) == 0);
				slots(200);	// the hang time over
				fresh_call();
				slots(200);
				rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);	// and one heard now is repeated
				slots(20);
				CHECK(sim.tx_begins == 3);
			} else if (part == HEADER || part == WHOLE) {
				int from = out_count;

				net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
				net_voice(MMDVM_DMR_DATA2, 0, 0x40);
				slots(8);
				CHECK(sim.tx_begins == 1 && sim.air_count > 0);
				CHECK(count_out(MMDVM_DMR_DATA1, from) > 0);	// the host still gets it
				CHECK(part == WHOLE || air_count_kind(DMR_BURST_VOICE, 0) == 0);
			}
		}
	}
	press = 1;
}

// The host's stream from before TX inhibit has no end: the next call goes out whole, from the host (another LC, or the
// same one after a pause) or heard; what is left of the old one, coming in between, changes nothing
static void test_inhibit_unended(void)
{
	for (int c = 0; c < 4; c++) {
		press = 1;
		sfr_on();
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, c == 1 ? LC2 : LC1);
		net_voice(MMDVM_DMR_DATA2, 0, 0x40);
		press = 0;
		net_voice(MMDVM_DMR_DATA2, 1, 0x41);
		press = 2;
		net_voice(MMDVM_DMR_DATA2, 2, 0x42);
		if (c == 1) {
			slots(7);
		}
		if (c == 3) {
			rx_lc(DMR_BURST_VOICE_LC_HEADER, LC2, 1, DMR_SYNC_TS1);
			rx_then_wait();
			for (uint8_t i = 0; i < 6; i++) {
				rx_voice(i, i, LC2, 1);
				net_voice(MMDVM_DMR_DATA2, (uint8_t)((i + 3) % 6), 0x43);	// the old one goes on
				rx_then_wait();
			}
			net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC1);
			rx_lc(DMR_BURST_TERMINATOR_LC, LC2, 1, DMR_SYNC_TS1);
			slots(20);
			CHECK(sim.tx_begins == 1 && air_count_kind(DMR_BURST_VOICE, 0) == 6);
		} else {
			if (c == 2) {
				press = 0;
				net_voice(MMDVM_DMR_DATA2, 3, 0x43);
				press = 3;
			}
			fresh_call();
		}
		CHECK(sim.air_count > 0 && sim.air[0].payload[8] == LC2[8]);
		slots(200);
		fresh_call();
	}
	press = 1;
}

// The header a host sends again and the same LC as a new call. how: 0 nothing between, 1 its terminator, 2 the host's
// abort, 3 SET_MODE idle, 4 a retune; `polled`: what came before TX inhibit has left the queue by then
static void test_inhibit_same_lc(void)
{
	static const uint32_t gaps[] = { 0, 30, 179, 180, 181, 999, 1000, 1001 };
	static const uint32_t froms[] = { 5000, 0u - 100u, 0u - 180u };	// the last frame just before the clock wraps too

	for (unsigned how = 0; how < 5; how++) {
		for (unsigned k = 0; k < 3 * 8 * 4; k++) {
			uint32_t gap = gaps[k % 8], from = froms[(k / 8) % 3];
			bool polled = (k / 24) & 1, under = (k / 24) & 2;

			press = 1;
			sfr_on();
			now = from - 60;
			mmdvm_poll(now);
			press = under ? 0 : 1;
			net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
			now = from;
			net_voice(MMDVM_DMR_DATA2, 0, 0x40);
			press = 0;
			if (polled) {
				mmdvm_poll(now);
			}
			press = 2;
			out_count = 0;
			switch (how) {
			case 1: net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2); break;
			case 2:
				host(MMDVM_DMR_ABORT, (const uint8_t[]){ 2 }, 1);
				CHECK(reply(MMDVM_ACK, MMDVM_DMR_ABORT, 0));
				break;
			case 3:
				host(MMDVM_SET_MODE, (const uint8_t[]){ MMDVM_MODE_IDLE }, 1);
				host(MMDVM_SET_MODE, (const uint8_t[]){ MMDVM_MODE_DMR }, 1);
				break;
			case 4:
				set_freq(438600000, 438600000);
				break;
			default: break;
			}
			if (how >= 2) {
				net_voice(MMDVM_DMR_DATA2, 1, 0x41);	// the rest of the aborted call
			}
			now += gap;
			unsigned at = sim.air_count, begins = sim.tx_begins;

			CHECK(begins == 0);
			net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
			for (uint8_t i = 0; i < 6; i++) {
				net_voice(MMDVM_DMR_DATA2, i, i);
				slot();
			}
			net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
			slots(30);

			bool fresh = how != 0 || gap >= 180;
			CHECK(sim.tx_begins == (fresh ? 1u : 0u));
			CHECK(air_count_kind(DMR_BURST_VOICE, at) == (fresh ? 6 : 0));
			if (!fresh) {
				fresh_call();
			}
		}
	}
	press = 1;
}

// The other order: a call the host makes after TX inhibit is aborted, then another with the same LC under the next one.
// The second doesn't start, nor does what still comes of the first
static void test_inhibit_abort_fresh_first(void)
{
	for (int c = 0; c < 4; c++) {
		press = 2;
		sfr_on();
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
		net_voice(MMDVM_DMR_DATA2, 0, 0x40);
		if (c & 1) {
			slots(4);
		}
		unsigned begins = sim.tx_begins;

		CHECK(begins == (unsigned)(c & 1));
		host(MMDVM_DMR_ABORT, NULL, 0);
		slots(4);
		unsigned at = sim.air_count;

		press = 0;
		if (c & 2) {
			net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
		}
		press = 3;
		for (uint8_t i = 1; i < 6; i++) {
			net_voice(MMDVM_DMR_DATA2, i, (uint8_t)(0x40 + i));
		}
		net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
		slots(60);			// its frames go nowhere, though the transmission may still be up
		CHECK(sim.tx_begins == begins && air_count_kind(DMR_BURST_VOICE, at) == 0);
		fresh_call();
	}
	press = 1;
}

// A call on the air as TX inhibit comes on goes on to its end, a CSBK in the middle or not, and what is heard then waits
// for a call of its own
static void test_inhibit_on_air(void)
{
	for (int c = 0; c < 2; c++) {
		press = 1;
		sfr_on();
		rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
		rx_then_wait();
		CHECK(sim.tx_begins == 1);
		press = 0;
		for (uint8_t i = 0; i < 12; i++) {
			if (i == 6) {
				press = c == 0 ? 0 : 2;
			}
			rx_voice((uint8_t)(i % 6), i, LC1, 1);
			rx_then_wait();
		}
		rx_lc(DMR_BURST_TERMINATOR_LC, LC1, 1, DMR_SYNC_TS1);
		slots(30);
		CHECK(sim.tx_begins == 1 && air_count_kind(DMR_BURST_VOICE, 0) == 12);
		if (c == 0) {
			rx_lc(DMR_BURST_VOICE_LC_HEADER, LC1, 1, DMR_SYNC_TS1);
			slots(20);
			CHECK(sim.tx_begins == 1);
			press = 3;
		}
		slots(200);
		fresh_call();
	}
	// The host's, with a CSBK of its own in it
	press = 1;
	sfr_on();
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_VOICE_LC_HEADER, LC2);
	net_voice(MMDVM_DMR_DATA2, 0, 0x40);
	slots(4);
	press = 0;
	press = 2;
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_CSBK, LC1);
	for (uint8_t i = 1; i < 6; i++) {
		net_voice(MMDVM_DMR_DATA2, i, (uint8_t)(0x40 + i));
		slots(2);
	}
	net_lc(MMDVM_DMR_DATA2, DMR_TYPE_TERMINATOR_LC, LC2);
	slots(30);
	CHECK(sim.tx_begins == 1 && air_count_kind(DMR_BURST_VOICE, 0) == 6);
	slots(200);
	fresh_call();
	press = 1;
}

int main(void)
{
	test_inhibit_heard_then_host();
	test_inhibit_unended();
	test_inhibit_same_lc();
	test_inhibit_abort_fresh_first();
	test_inhibit_on_air();
	test_inhibit_event_queue();
	test_inhibit_retry();
	test_inhibit_reads();
	test_inhibit();
	test_trigger();
	test_rf_call();
	test_net_stream();
	test_guard();
	test_rf_priority();
	test_silent_call();
	test_keyed_voice_rejoin();
	test_silent_call_split();
	test_split_lost_echo();
	test_rx_fec();
	test_echo_and_late_entry();
	test_vendor();
	test_beacon();
	printf("# " SUITE ": %d checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures != 0;
}
