// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What the radio sends when a flash read fails: the radio core with every mode, the real codeplug code and a simulated
// NOR flash. For a channel of every kind each flash read is made to fail, once alone and once with every read after
// it, while the radio starts on the channel, while the channel is selected, and in the other places the radio core
// reads one (step_name[]). What a PTT press then sends is compared with the run without a fault: the same, nothing at
// all, or something else, which is a fault. After that the flash reads again and a second press must send what it
// always did, without a restart. An emergency call must go out all the same, on the channel's own frequency.
//
// EXPECTED FAILURES: known[], below, marks the faults of today. The run passes while they are there, and fails when a
// marked one is gone, so its mark comes off with the fix, or when there is one without a mark. --strict counts every
// one as a failure. --full takes every start of a lasting failure, --list prints each case, and
// --one <step> <kind> <mode> <read> runs one with its reads logged.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>
#include "radio/radio_sm.h"
#include "radio/radio_dstar.h"
#include "radio/radio_p25.h"
#include "radio/radio_trunk.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_modes.h"
#include "codeplug/codeplug_records.h"
#include "codeplug/codeplug_tag.h"
#include "air/air_syms.h"
#include "dstar/dstar_engine.h"
#include "nxdn/nxdn.h"
#include "nxdn/nxdn_codeplug.h"
#include "p25/p25_codeplug.h"
#include "ysf/ysf_codeplug.h"
#include "m17/m17_call.h"
#include "m17/m17_codeplug.h"
#include "dstar/dstar_codeplug.h"
#include "dmr/dmrAes.h"
#include "dmr/dmr_emergency.h"
#include "settings/settings.h"
#include "storage/storage.h"
#include "sim/dmr_sim_modem.h"
#include "sim/sim_flash.h"

#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)
static int failures;

void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}

// radio_dstar_mem.c's, but for the engine: with the PC's pointers D-STAR's does not fit YSF's block
void *radio_dstar_voice_mem(size_t *len) { return radio_p25_idle_mem(len); }
void *radio_dstar_engine_mem(size_t *len)
{
	static dstar_engine_t mem __attribute__((aligned(8)));
	*len = sizeof mem;
	return &mem;
}

bool dmr_iddb_lookup(uint32_t id, char *out, size_t len) { (void)id; (void)out; (void)len; return false; }

// ---- the board ----
static uint32_t now;
uint32_t hal_millis(void) { return now; }
uint32_t hal_micros(void) { return now * 1000u; }
static struct {
	uint32_t rx_hz;
	bool keyed;
	int tx_calls;
	uint32_t tx_hz;
	uint8_t tx_bw, tx_power;
	subtone_t tx_tone;
} hw;

static void r_init(void) {}
static void r_set_mode(radio_mode_t m) { sim.refuse_start = m != RADIO_MODE_DMR; }
static bool r_rx(uint32_t hz, radio_bw_t bw, const subtone_t *t) { (void)bw; (void)t; hw.rx_hz = hz; return true; }
static bool r_tx(uint32_t hz, radio_bw_t bw, uint8_t p, const subtone_t *t)
{
	hw.tx_calls++;
	hw.tx_hz = hz;
	hw.tx_bw = (uint8_t)bw;
	hw.tx_power = p;
	hw.tx_tone = *t;
	hw.keyed = true;
	return true;
}
static void r_tx_off(void) { hw.keyed = false; }
static void r_status(radio_status_t *st) { memset(st, 0, sizeof *st); st->rssi_dbm = -125; st->noise = 120; st->tone_ok = true; }
static void r_audio(bool on) { (void)on; }
static bool r_tx_tone(uint16_t hz) { (void)hz; return true; }
static bool r_tx_tone_key(bool down) { (void)down; return true; }
static bool r_tx_dtmf(char d) { (void)d; return true; }
static const hal_radio_t radio = { .init = r_init, .set_mode = r_set_mode, .rx = r_rx, .tx = r_tx, .tx_off = r_tx_off,
				   .status = r_status, .audio = r_audio, .tx_tone = r_tx_tone,
				   .tx_tone_key = r_tx_tone_key, .tx_dtmf = r_tx_dtmf };

static bool ptt_stuck(void) { return false; }
static const hal_input_t input = { .ptt_line_stuck = ptt_stuck };
static struct { audio_block_cb_t cb; void *ctx; bool on; } aud;
static bool a_start(audio_block_cb_t cb, void *ctx) { aud.cb = cb; aud.ctx = ctx; aud.on = true; return true; }
static void a_stop(void) { aud.on = false; }
static void a_pcm(bool on) { (void)on; }
static void a_route(uint8_t set) { (void)set; }
static const hal_audio_t audio = { .start = a_start, .stop = a_stop, .speaker_pcm = a_pcm, .speakers = SPEAKER_ALL,
				   .speaker_route = a_route };
static bool v_present(void) { return true; }
static void v_reset(void) {}
static void v_encode(const int16_t *pcm, uint8_t *bits) { (void)pcm; memset(bits, 0, VOCODER_BITS); }
static void v_decode(const uint8_t *bits, int16_t *pcm) { (void)bits; memset(pcm, 0, VOCODER_FRAME_SAMPLES * 2); }
static uint32_t v_options(void) { return VOCODER_OPT_NOISE_REDUCTION | VOCODER_OPT_TONE_FRAMES | VOCODER_OPT_AGC; }
static void v_set_options(uint32_t o) { (void)o; }
static uint64_t lend_mem[HAL_VOCODER_LEND_MIN / 8];
static void *v_lend(size_t *len) { *len = sizeof lend_mem; return lend_mem; }
static const hal_vocoder_t vocoder = { v_present, v_reset, v_encode, v_decode, NULL, v_options, v_set_options, NULL,
				       v_lend };
static void p_led(uint8_t which, bool on) { (void)which; (void)on; }
static const hal_power_t power = { .led = p_led };

// The air interface: a chunk every 30 ms, noise when receiving. What is sent is summed (FNV-1a), the first symbols
// only, so a longer press reads the same
#define AIR_CHUNK	144
#define AIR_DEPTH	4
#define AIR_SUMMED	2016u
#define NXDN_HEAD	(480u + NXDN_PREAMBLE_SYMS + 192u)	// 200 ms of lead-in, then the frame with the IDs and the cipher
#define M17_HEAD	(2u * 192u)			// the preamble and the link setup frame
static struct {
	air_event_cb_t cb;
	void *ctx;
	bool open, on, started;
	air_tx_chunk_t q[AIR_DEPTH];
	uint8_t qn;
	uint32_t now_us, sum;
	unsigned sent;
	uint32_t rate;
} air;
static void air_ev(uint8_t kind, const air_chunk_t *c)
{
	air_event_t e = { .kind = kind, .t_us = air.now_us, .chunk = c };
	if (air.cb != NULL)
		air.cb(&e, air.ctx);
}
static uint32_t air_fit(const air_profile_t *p)
{
	return p->sym_rate == 4800 || p->sym_rate == 2400 ? AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT : 0;
}
static bool air_open(const air_profile_t *p, air_event_cb_t cb, void *ctx)
{
	air.cb = cb;
	air.ctx = ctx;
	air.open = true;
	air.on = false;
	air.qn = 0;
	air.rate = p != NULL ? p->sym_rate : 0;
	return true;
}
static void air_close(void) { air.open = air.on = false; air.cb = NULL; air.qn = 0; }
static void air_restart(void) {}
static bool air_begin(void) { if (air.qn == 0 || !air.open) return false; air.on = true; air.started = false; return true; }
static bool air_queue(const air_tx_chunk_t *c)
{
	if (air.qn == AIR_DEPTH)
		return false;
	air.q[air.qn++] = *c;
	return true;
}
static uint8_t air_space(void) { return (uint8_t)(AIR_DEPTH - air.qn); }
static void air_end(void) { if (air.qn != 0) air.q[air.qn - 1].flags |= AIR_TX_LAST; }
static void air_abort(void) { air.qn = 0; air.on = false; air_ev(AIR_EV_TX_DONE, NULL); }
static uint32_t air_now(void) { return air.now_us; }
static bool air_load(uint32_t *w, uint32_t *s) { *w = 1000; *s = 20000; return true; }
static const hal_air_t air_hal = { air_fit, air_open, air_close, air_restart, air_begin, air_queue, air_space, air_end,
				   air_abort, air_now, NULL, NULL, air_load, NULL, AIR_CHUNK, AIR_DEPTH, 60, 100 };
// The symbols of a call that are compared: up to where the voice of one call differs from the next's
static uint32_t air_head = AIR_SUMMED;
static void air_step(void)
{
	air.now_us += 30000;
	if (!air.on) {
		static uint32_t rng = 0x1234567;
		uint8_t noise[AIR_CHUNK / 4];
		int8_t soft[AIR_CHUNK];
		for (unsigned i = 0; i < sizeof noise; i++) {
			rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
			noise[i] = (uint8_t)rng;
		}
		for (unsigned i = 0; i < AIR_CHUNK; i++)
			soft[i] = (int8_t)(32 * air_sym_level(air_sym_get(noise, (uint16_t)i)));
		air_chunk_t c = { .t_us = air.now_us, .nsyms = AIR_CHUNK, .sync_at = -1, .hard = noise, .soft = soft };
		if (air.open)
			air_ev(AIR_EV_RX, &c);
		return;
	}
	if (!air.started) {
		air.started = true;
		air_ev(AIR_EV_TX_STARTED, NULL);
	}
	if (air.qn == 0) {
		air_ev(AIR_EV_TX_UNDERRUN, NULL);
		return;
	}
	air_tx_chunk_t c = air.q[0];
	memmove(air.q, air.q + 1, (size_t)(--air.qn) * sizeof c);
	for (unsigned i = 0; i < c.nsyms && air.sent < air_head; i++, air.sent++)
		air.sum = (air.sum ^ air_sym_get(c.syms, (uint16_t)i)) * 16777619u;
	if (c.flags & AIR_TX_LAST) {
		air.on = false;
		air_ev(AIR_EV_TX_DONE, NULL);
	} else {
		air_ev(AIR_EV_TX_SPACE, NULL);
	}
}

static const band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
static const char *const power_names[] = { "L", "M", "H" };
const board_t board = {
	.name = "test", .bands = bands, .band_count = 2, .power_count = 3, .power_names = power_names, .power_default = 1,
	.radio = &radio, .power = &power, .input = &input, .dmr = &sim_modem, .audio = &audio, .vocoder = &vocoder,
	.air = &air_hal, .flash = &sim_flash,
};

// ---- the codeplug the radio starts with ----
#define FLASH_SIZE	0x200000u
static const hal_flash_map_t map = { .settings_addr = 0x11000, .settings_size = 0x8000, .journal_addr = 0x19000,
				     .openfw_eeprom = 0, .openfw_flash = 0x20000, .openfw_end = FLASH_SIZE,
				     .calibration_addr = 0x10000, .calibration_size = 0x200 };

// Every channel transmits on its own frequency, so what went out says whose channel it was
enum { K_FM = 1, K_DMR, K_DMR_LIST, K_AES, K_AES_BASE, K_NXDN, K_P25, K_P25_ENC, K_YSF, K_M17, K_DSTAR, K_HOME, K_END };
static const char *const kind_name[K_END] = { "", "FM", "DMR", "DMR list", "DMR AES", "DMR AES own rec", "NXDN scr", "P25",
					      "P25 encr", "YSF", "M17", "D-STAR", "home" };
#define HZ(k)	(440000000u + (uint32_t)(k) * 100000u)

static channel_t chan(unsigned k, uint8_t mode)
{
	channel_t c = { .rx_hz = HZ(k), .tx_hz = HZ(k), .mode = mode, .bw = RADIO_BW_12K5, .power = 2, .color_code = 3,
			.timeslot = 2, .contact = 1, .system = CODEPLUG_SYSTEM_NONE };
	snprintf(c.name, sizeof c.name, "CH %u", k);
	return c;
}

static void sys_put(uint8_t n, uint8_t type, const char *name)
{
	uint8_t v[CODEPLUG_SYS_HDR + 2] = { type, CODEPLUG_SYS_TX };
	memcpy(&v[12], name, strlen(name));
	CHECK(codeplug_kv_set((uint16_t)(CODEPLUG_KEY_SYSTEM + n), v, sizeof v));
}

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }

// A trunked channel of each kind with its system, outside the zone (dmr-trunking-codeplug.md, p25-trunking-codeplug.md)
enum { N_T3 = 21, N_P25T, N_FALLBACK };
static void ctl_put(unsigned entry, uint8_t sys, uint32_t hz)
{
	uint8_t v[CODEPLUG_SYS_ENTRY_HDR + 11] = { sys, CODEPLUG_ENTRY_CHANNEL, sys == 3 ? CODEPLUG_GROUP_NONE : 0, CODEPLUG_ENTRY_CONTROL };
	put16(&v[4], entry);
	put32(&v[6], hz);
	put32(&v[10], hz + 5000000u);
	v[14] = 0xFF;
	CHECK(codeplug_kv_set((uint16_t)(CODEPLUG_KEY_SYS_CHAN + entry), v, sizeof v));
}
static void trunk_make(void)
{
	channel_t ch = chan(N_FALLBACK, RADIO_MODE_FM);
	CHECK(codeplug_set_channel(N_FALLBACK, &ch));
	uint8_t v[CODEPLUG_SYS_HDR + 27] = { CODEPLUG_SYSTYPE_DMR_TRUNK, CODEPLUG_SYS_TX, CODEPLUG_SHARE_WHOLE, 4 };
	uint8_t *b = &v[CODEPLUG_SYS_HDR];
	put16(&v[8], N_FALLBACK);
	put16(&v[10], codeplug_name_check(ch.name));
	memcpy(&v[12], "T3", 2);
	b[0] = 1;
	b[1] = 5;
	b[3] = 1;
	b[4] = 2;
	b[7] = 45;
	b[22] = 2;
	b[23] = 1;
	b[25] = 2;
	CHECK(codeplug_kv_set(CODEPLUG_KEY_SYSTEM + 3, v, sizeof v));
	v[0] = CODEPLUG_SYSTYPE_P25_TRUNK;
	const p25_tsys_t ps = { 0xBEE00, 0x3A1, P25_NAC_ANY, P25_TSYS_SKIP_ENC, 3, -95 };
	p25_tsys_encode(&ps, b);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_SYSTEM + 4, v, CODEPLUG_SYS_HDR + P25_CP_TSYS_LEN));
	ctl_put(1, 3, 451000000);
	ctl_put(2, 3, 452000000);
	ctl_put(3, 4, 453000000);
	ctl_put(4, 4, 454000000);
	uint8_t plan[CODEPLUG_SYS_ENTRY_HDR + P25_CP_IDEN_LEN] = { 4, CODEPLUG_ENTRY_PLAN };
	const p25_iden_t id = { 451006250, 6250, 5000000, 12500, P25_IDEN_FDMA, 1 };
	p25_iden_encode(&id, &plan[CODEPLUG_SYS_ENTRY_HDR]);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_SYS_CHAN + 5, plan, sizeof plan));
	for (unsigned n = N_T3; n <= N_P25T; n++) {
		ch = chan(n, RADIO_MODE_DMR);
		ch.listen_list = 1;
		ch.rx_only = true;
		CHECK(codeplug_set_channel((uint16_t)n, &ch));
		codeplug_tag_t t = { .kind = n == N_T3 ? CODEPLUG_KIND_DMR_TRUNK : CODEPLUG_KIND_P25_TRUNK,
				     .system = n == N_T3 ? 3 : 4, .flags = CODEPLUG_TAG_TX };
		CHECK(codeplug_tag_write((uint16_t)n, ch.name, &t, NULL, 0));
	}
}

// What a second codeplug has otherwise, to see that the comparison notices it
enum { D_IDS = 1, D_TARGETS = 2, D_CODES = 4, D_KEYRING = 8 };
static void codeplug_make(unsigned other)
{
	const unsigned ids = (other & D_IDS) != 0, to = (other & D_TARGETS) != 0, code = (other & D_CODES) != 0;
	storage_init();
	codeplug_init();
	CHECK(codeplug_set_dmr_id(3141592 + ids));
	CHECK(codeplug_set_radio_name("N0CALL"));
	contact_t c = { .name = "Group", .id = 3101 + 10 * to, .type = CONTACT_GROUP };
	CHECK(codeplug_set_contact(1, &c));
	c.id = 3102 + 10 * to;
	CHECK(codeplug_set_contact(2, &c));
	listen_list_t l = { .name = "List", .count = 1, .contacts = { 2 } };
	CHECK(codeplug_set_listen_list(1, &l));

	channel_t ch = chan(K_FM, RADIO_MODE_FM);
	ch.contact = 0;
	ch.tx_tone = (subtone_t){ TONE_CTCSS, (uint16_t)(1000 + 35 * code) };
	CHECK(codeplug_set_channel(K_FM, &ch));
	ch = chan(K_DMR, RADIO_MODE_DMR);
	ch.color_code = (uint8_t)(3 + code);
	CHECK(codeplug_set_channel(K_DMR, &ch));
	ch = chan(K_DMR_LIST, RADIO_MODE_DMR);
	ch.contact = 0;
	ch.listen_list = 1;
	CHECK(codeplug_set_channel(K_DMR_LIST, &ch));

	sys_put(1, CODEPLUG_KIND_DMR_AES, "AES");
	uint8_t key[CODEPLUG_TRAFFIC_HDR + DMR_AES_KEY_BYTES] = { 1, 0x25, 7 };
	for (unsigned i = 0; i < DMR_AES_KEY_BYTES; i++)
		key[CODEPLUG_TRAFFIC_HDR + i] = (uint8_t)(i * 7u + 1u);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_TRAFFIC, key, sizeof key));
	ch = chan(K_AES, RADIO_MODE_DMR);
	ch.kind = CODEPLUG_KIND_DMR_AES;
	ch.system = 1;
	ch.aes_ref = 1 + 7;
	CHECK(codeplug_set_channel(K_AES, &ch));
	// The same on a record that is a DMR channel of its own and may transmit
	ch = chan(K_AES_BASE, RADIO_MODE_DMR);
	CHECK(codeplug_set_channel(K_AES_BASE, &ch));
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_DMR_AES, .system = 1, .flags = CODEPLUG_TAG_TX | CODEPLUG_TAG_BASE_OWN };
	static const uint8_t aes_ref[] = { 0x25, 7 };
	CHECK(codeplug_tag_write(K_AES_BASE, ch.name, &t, aes_ref, sizeof aes_ref));

	sys_put(2, CODEPLUG_KIND_NXDN, "NXDN");
	const uint8_t scr[CODEPLUG_TRAFFIC_HDR + 2] = { 2, NXDN_CIPHER_SCRAMBLE, 5, 0, 0, 0x34, 0x12 };
	CHECK(codeplug_kv_set(CODEPLUG_KEY_TRAFFIC + 1, scr, sizeof scr));
	ch = chan(K_NXDN, RADIO_MODE_DMR);
	const nxdn_conv_t nx = { .rate9600 = false, .rx_ran = 7, .tx_ran = (uint8_t)(7 + code) };
	CHECK(nxdn_conv_save(K_NXDN, &ch, &nx));
	uint8_t nxp[NXDN_CP_CONV_LEN + 2];
	nxdn_conv_encode(&nx, nxp);
	nxp[3] = NXDN_CIPHER_SCRAMBLE;
	nxp[4] = 5;
	t = (codeplug_tag_t){ .kind = CODEPLUG_KIND_NXDN, .system = 2, .flags = CODEPLUG_TAG_TX };
	CHECK(codeplug_tag_write(K_NXDN, ch.name, &t, nxp, sizeof nxp));

	const p25_conv_t p = { .rx_nac = 0x123, .tx_nac = (uint16_t)(0x123 + code) };
	ch = chan(K_P25, RADIO_MODE_DMR);
	CHECK(p25_conv_save(K_P25, &ch, &p));
	ch = chan(K_P25_ENC, RADIO_MODE_DMR);
	CHECK(p25_conv_save(K_P25_ENC, &ch, &p));
	uint8_t pp[P25_CP_ENCRYPT_AT + 1] = { 0 };
	p25_conv_encode(&p, pp);
	pp[P25_CP_ENCRYPT_AT] = 1;
	t = (codeplug_tag_t){ .kind = CODEPLUG_KIND_P25, .system = CODEPLUG_SYSTEM_NONE, .flags = CODEPLUG_TAG_TX };
	CHECK(codeplug_tag_write(K_P25_ENC, ch.name, &t, pp, sizeof pp));

	ch = chan(K_YSF, RADIO_MODE_DMR);
	const ysf_chan_t y = { .tx_dgid = (uint8_t)(42 + code), .voice = YSF_CP_VOICE_DN };
	CHECK(ysf_chan_save(K_YSF, &ch, &y));
	ch = chan(K_M17, RADIO_MODE_DMR);
	m17_chan_t m = { .can = (uint8_t)(9 + code), .dest = "W1A" };
	m.dest[3] = to ? 'X' : 'W';
	CHECK(m17_chan_save(K_M17, &ch, &m));
	ch = chan(K_DSTAR, RADIO_MODE_DMR);
	dstar_route_t d = { { "CQCQCQ", "N0ABC B", "N0ABC G" } };
	d.call[0][5] = to ? 'X' : 'Q';
	CHECK(dstar_chan_save(K_DSTAR, &ch, &d));

	uint8_t id4[P25_CP_RADIO_LEN], id2[NXDN_CP_RADIO_LEN], call[16];
	p25_unit_id_encode(777001 + ids, id4);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_MODE_SET + CODEPLUG_KIND_P25, id4, sizeof id4));
	nxdn_unit_id_encode((uint16_t)(4321 + ids), id2);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_MODE_SET + CODEPLUG_KIND_NXDN, id2, sizeof id2));
	ysf_radio_encode(ids ? &(ysf_radio_t){ { "K1YSX" } } : &(ysf_radio_t){ { "K1YSF" } }, call);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_MODE_SET + CODEPLUG_KIND_YSF, call, YSF_CP_CALL_LEN));
	m17_radio_encode(ids ? &(m17_radio_t){ { "K1MSX" } } : &(m17_radio_t){ { "K1MSV" } }, call);
	CHECK(codeplug_kv_set(CODEPLUG_KEY_MODE_SET + CODEPLUG_KIND_M17, call, M17_CP_CALL_LEN));
	dstar_radio_t my = { .my = "K1DS", .suffix = "TEST" };
	my.my[4] = ids ? 'X' : 'T';
	CHECK(dstar_radio_save(&my));

	ch = chan(K_HOME, RADIO_MODE_FM);
	ch.contact = 0;
	CHECK(codeplug_set_channel(K_HOME, &ch));
	zone_t z = { .name = "Zone", .count = K_END - 1 };
	for (unsigned k = 1; k < K_END; k++)
		z.channels[k - 1] = (uint16_t)k;
	CHECK(codeplug_set_zone(0, &z));
	if (other & D_KEYRING) {	// another editor's key list: its NXDN channels then read otherwise (codeplug_tag.c)
		uint8_t h[16] = { 'D', 'V', 'A', 'E', 'S', '1', 0, 0, 4, 96 };
		put32(&h[12], storage_crc32(0, h, 12));
		CHECK(storage_write(0x7C00u, h, sizeof h));
	}
	trunk_make();
	settings_init();
	storage_sync();
}

// ---- the flash that fails: only the codeplug's reads, the settings store is another matter ----
enum { F_NONE, F_ONCE, F_FROM };
static struct {
	uint8_t mode;
	uint32_t at, n;		// the read that fails, reads counted
	uint32_t addr;		// the first that failed
	bool hit, log;
} flt;
static bool (*real_read)(uint32_t addr, void *buf, uint32_t len);
static bool faulty_read(uint32_t addr, void *buf, uint32_t len)
{
	if (addr < map.calibration_addr || addr >= map.openfw_flash) {
		uint32_t i = flt.n++;
		if (flt.log)
			printf("%u t=%u %06x+%u\n", i, now, addr, len);
		if ((flt.mode == F_ONCE && i == flt.at) || (flt.mode == F_FROM && i >= flt.at)) {
			if (!flt.hit)
				flt.addr = addr;
			flt.hit = true;
			memset(buf, 0xA5, len);
			return false;
		}
	}
	return real_read(addr, buf, len);
}

// ---- the radio ----
static radio_sm_t sm;
static void run(uint32_t ms)
{
	for (uint32_t t = 0; t < ms; t += 5) {
		now += 5;
		if (now % 30 == 0) {
			sim_slot();
			air_step();
		}
		if (aud.on && aud.cb != NULL && now % 20 == 0) {
			static const int16_t mic[AUDIO_BLOCK_SAMPLES];
			int16_t spk[AUDIO_BLOCK_SAMPLES];
			aud.cb(mic, spk, aud.ctx);
		}
		if (now % RADIO_TICK_MS == 0)
			radio_sm_tick(&sm, now);
		if (now % RADIO_POLL_MS == 0)
			radio_sm_poll(&sm, now);
	}
}
static void req(uint8_t type, int32_t arg)
{
	radio_req_t r = { .type = type, .arg = arg };
	radio_sm_request(&sm, &r, now);
}

typedef struct {
	int tx_calls;		// carriers
	uint32_t hz, sum;	// where, and a sum of what was sent
	uint16_t number;	// the channel the screen shows
	uint8_t deny;
	uint32_t dst, src;	// DMR: the voice header's
	uint8_t opts;		// DMR: its service options
} sent_t;

// Press PTT, hold it, let go, and note what went out
static sent_t press(void)
{
	sent_t s = { 0 };
	int calls = hw.tx_calls;
	air.sum = 2166136261u;
	air.sent = 0;
	unsigned from = sim.air_count;
	hw.tx_hz = 0;
	req(RREQ_PTT, 1);
	run(900);
	s.deny = sm.view.tx_deny;
	s.number = sm.view.channel_number;
	req(RREQ_PTT, 0);
	run(700);
	s.tx_calls = hw.tx_calls - calls;
	if (s.tx_calls == 0)
		return s;
	s.hz = hw.tx_hz;
	uint32_t h = air.sum;
	#define MIX(v)	(h = (h ^ (uint32_t)(v)) * 16777619u)
	MIX(hw.tx_hz); MIX(hw.tx_bw); MIX(hw.tx_power); MIX(hw.tx_tone.type); MIX(hw.tx_tone.value); MIX(air.sent == 0);
	MIX(air.sent == 0 ? 0 : air.rate);
	for (unsigned i = from; i < sim.air_count && i < from + 8u && i < SIM_AIR_MAX; i++) {
		const sim_air_t *a = &sim.air[i];
		if (i == from)
			MIX(sim.cfg.cc);
		if (a->kind == DMR_BURST_VOICE_LC_HEADER) {	// not the PI header: an encrypted call's number is new each time
			MIX(a->ts);
			for (unsigned b = 0; b < 9u; b++)
				MIX(a->payload[b]);
			s.opts = a->payload[2];
			s.dst = (uint32_t)a->payload[3] << 16 | (uint32_t)a->payload[4] << 8 | a->payload[5];
			s.src = (uint32_t)a->payload[6] << 16 | (uint32_t)a->payload[7] << 8 | a->payload[8];
		}
	}
	s.sum = h;
	return s;
}

// The emergency key: the alarm, then the call with the microphone open by itself
static sent_t emergency(void)
{
	sent_t s = { 0 };
	int calls = hw.tx_calls;
	unsigned from = sim.air_count;
	hw.tx_hz = 0;
	(void)dmr_emergency_start();
	run(6000);
	s.deny = sm.view.tx_deny;
	s.number = sm.view.channel_number;
	dmr_emergency_cancel();
	run(1500);
	s.tx_calls = hw.tx_calls - calls;
	s.hz = hw.tx_hz;
	s.sum = hw.tx_hz;
	for (unsigned i = from; i < sim.air_count && i < SIM_AIR_MAX; i++) {
		const sim_air_t *a = &sim.air[i];
		if (a->kind == DMR_BURST_VOICE_LC_HEADER) {
			s.opts = a->payload[2];
			s.dst = (uint32_t)a->payload[3] << 16 | (uint32_t)a->payload[4] << 8 | a->payload[5];
			s.src = (uint32_t)a->payload[6] << 16 | (uint32_t)a->payload[7] << 8 | a->payload[8];
		}
	}
	return s;
}

// ---- one case, in a process of its own (the modules keep state a radio's start would clear) ----
// Where the reads fail: the radio starts on the channel; the channel is selected; it is copied to the VFO; a scan that
// began on it is canceled; a Tier III session begun on it ends; it is selected and the emergency key pressed; the radio
// starts on it with another editor's key list in the codeplug; a trunked channel's system is loaded
enum { S_START, S_SELECT, S_VFO, S_SCAN, S_T3, S_EMERGENCY, S_START_EM, S_KEYRING, S_TRUNK, S_END };
static const char *const step_name[S_END] = { "start", "select", "VFO copy", "scan cancel", "T3 end", "emergency", "start+emergency",
					      "other keys", "trunk load" };
static bool step_kind(uint8_t step, uint8_t kind)
{
	switch (step) {
	case S_EMERGENCY: return kind >= K_DMR && kind <= K_AES_BASE;	// a DMR call
	case S_START_EM: return kind == K_DMR || kind == K_AES_BASE;
	case S_KEYRING: return kind == K_NXDN;
	case S_TRUNK: return kind == N_T3 || kind == N_P25T;
	case S_VFO: return kind < K_DSTAR;	// has no VFO form
	case S_T3: return kind <= K_AES_BASE;	// the others stay on another mode afterwards, also without a fault
	default: return kind < K_HOME;
	}
}
typedef struct {
	bool done, hit;
	uint32_t reads, addr;
	sent_t first, second;	// with the fault, and after the flash reads again
} result_t;

static uint8_t *image;		// the flash, shared
static void flash_on(void)
{
	sim_flash_create(FLASH_SIZE, &map);
	memcpy(sim_flash_data, image, FLASH_SIZE);
	real_read = sim_flash.read;
	sim_flash.read = faulty_read;
	storage_init();
}

// A trunked channel's set-up, as the radio core has it read when the channel is selected: what the radio registers,
// asks for and transmits comes from it. A call needs a system's answer, so the set-up is compared, not what is sent
static void trunk_load(uint16_t number, sent_t *out)
{
	static radio_t3_setup_t t3;
	static p25_trunk_cfg_t p25;
	channel_t ch, fb = { 0 };
	const uint8_t *p = (const uint8_t *)&p25;
	size_t len = sizeof p25;
	uint32_t h = 2166136261u;
	memset(&p25, 0, sizeof p25);
	*out = (sent_t){ .number = number };
	if (!codeplug_channel(number, &ch))
		return;
	if (number == N_T3) {
		out->tx_calls = radio_t3_usable(ch.system) && radio_t3_load(ch.system, &t3) && !ch.rx_only;
		radio_t3_talk(&ch, &t3);
		MIX(radio_t3_fallback(number, &t3, &fb));
		MIX(fb.rx_hz);
		t3.cfg.auth.sites = NULL;	// into t3 itself
		t3.cfg.plan.table = NULL;
		p = (const uint8_t *)&t3;
		len = sizeof t3;
	} else {
		out->tx_calls = p25_trunk_load(number, &ch, &p25) && !ch.rx_only;
	}
	for (size_t i = 0; i < len; i++)
		MIX(p[i]);
	if (out->tx_calls != 0)
		out->sum = h;
}

static void one(uint8_t step, uint8_t kind, uint8_t mode, uint32_t at, result_t *r)
{
	air_head = kind == K_NXDN ? NXDN_HEAD : kind == K_M17 ? M17_HEAD : AIR_SUMMED;
	flash_on();
	settings_init();
	if (step == S_TRUNK) {
		codeplug_init();
		flt.mode = mode, flt.at = at, flt.n = 0;
		trunk_load(kind, &r->first);
		r->reads = flt.n;
		r->hit = flt.hit;
		r->addr = flt.addr;
		flt.mode = F_NONE;
		trunk_load(kind, &r->second);
		r->done = true;
		return;
	}
	settings_t *st = settings_begin();
	st->zone_index = 0;
	bool here = step != S_SELECT && step != S_EMERGENCY;	// the radio starts on the channel itself
	st->channel = here ? kind : K_HOME;
	st->zone_pos = (uint16_t)(st->channel - 1u);
	settings_end(0);
	settings_flush();
	sim_reset();
	now = 1000;
	#define FAIL_NOW()	(flt.mode = mode, flt.at = at, flt.n = 0)
	bool em = step == S_EMERGENCY || step == S_START_EM;
	if (step == S_START || step == S_START_EM || step == S_KEYRING)
		FAIL_NOW();
	codeplug_init();
	radio_sm_init(&sm, now);
	run(300);
	switch (step) {
	case S_SELECT:
	case S_EMERGENCY:
		FAIL_NOW();
		req(RREQ_ZONE_POS, kind - 1);
		break;
	case S_VFO:
		FAIL_NOW();
		req(RREQ_VFO_COPY, 0);
		break;
	case S_SCAN:
		req(RREQ_SCAN, RSCAN_ZONE);
		for (int i = 0; i < 400 && sm.view.channel_number == kind; i++)
			run(5);
		CHECK(sm.view.channel_number != kind);
		FAIL_NOW();
		req(RREQ_SCAN, RSCAN_CANCEL);
		break;
	case S_T3: {
		radio_t3_setup_t *t = radio_t3_staged();
		radio_t3_reset(t);
		t->cfg.ctrl[0] = (t3_chan_t){ .lcn = 1, .rx_hz = 451000000, .tx_hz = 451000000, .cc = 1 };
		t->cfg.nctrl = 1;
		req(RREQ_T3, RADIO_T3_START);
		run(300);
		CHECK(sm.view.ch.rx_hz == 451000000);
		FAIL_NOW();
		req(RREQ_T3, RADIO_T3_STOP);
		break;
	}
	default: break;
	}
	run(100);
	settings_flush();	// the housekeeping task's: DMR AES waits for the numbers it reserved to be saved
	run(200);
	r->first = em ? emergency() : press();
	r->reads = flt.n;
	r->hit = flt.hit;
	r->addr = flt.addr;
	flt.mode = F_NONE;
	settings_flush();
	run(2500);		// the once-a-second read, with time for the radio to settle
	settings_flush();
	run(200);
	r->second = em ? emergency() : press();
	r->done = true;
}

static long cpus;
static long busy;
static void reap(bool all)
{
	while (busy > 0 && (all || busy >= cpus)) {
		int st;
		if (wait(&st) < 0)
			break;
		busy--;
		if (!WIFEXITED(st) || WEXITSTATUS(st) != 0) {
			printf("FAIL a case ended with status %#x\n", (unsigned)st);
			failures++;
		}
	}
}
static void spawn(uint8_t step, uint8_t kind, uint8_t mode, uint32_t at, result_t *r)
{
	reap(false);
	fflush(stdout);
	pid_t p = fork();
	if (p == 0) {
		failures = 0;
		one(step, kind, mode, at, r);
		fflush(stdout);
		_exit(failures != 0);
	}
	if (p < 0) {
		printf("FAIL fork\n");
		exit(1);
	}
	busy++;
}

static const char *area(uint32_t a)
{
	return a >= CODEPLUG_KV_ADDR && a < CODEPLUG_KV_ADDR + STORAGE_SECTOR ? "key area" :
	       a >= 0x20000u + 0x8D6A0u ? "list" : a >= 0x20000u + 0x87620u ? "contact" :
	       a >= 0x20000u + 0x7B1B0u ? "channel bank" : a >= 0x8010u && a < 0xE000u ? "zone" :
	       a >= 0x7C00u && a < 0x7C10u ? "keyring" : a >= 0x3780u && a < 0x7500u ? "channel" : a < 0x3780u ? "general" : "other";
}

// What a case came to
enum { V_SAME, V_REFUSED, V_STAYED, V_WRONG, V_STUCK, V_N };
static uint8_t verdict(const result_t *r, const result_t *good, uint8_t kind, uint8_t step)
{
	const sent_t *s = &r->first, *g = &good->first;
	bool stayed = (step == S_SELECT || step == S_EMERGENCY) && s->number == K_HOME && kind != K_HOME;
	if (stayed && (s->hz == HZ(K_HOME) || s->tx_calls == 0))
		return V_STAYED;	// the screen names the channel it is still on
	if (s->tx_calls != 0 && (g->tx_calls == 0 || s->sum != g->sum))
		return V_WRONG;
	return s->tx_calls == 0 && g->tx_calls != 0 ? V_REFUSED : V_SAME;
}

// The modules keep what a start would clear, so the codeplug is written in a process of its own
static bool image_make(unsigned other)
{
	fflush(stdout);
	pid_t p = fork();
	if (p == 0) {
		failures = 0;
		sim_flash_create(FLASH_SIZE, &map);
		codeplug_make(other);
		memcpy(image, sim_flash_data, FLASH_SIZE);
		fflush(stdout);
		_exit(failures != 0);
	}
	int st;
	if (p < 0 || waitpid(p, &st, 0) < 0 || st != 0) {
		printf("FAIL the codeplug was not written\n");
		return false;
	}
	return true;
}

// What was sent must read otherwise for another ID, another target and another tone or code, or "the same" says nothing
static bool notices(result_t *r)
{
	static const uint8_t has[K_END] = {
		[K_FM] = D_CODES, [K_DMR] = D_IDS | D_TARGETS | D_CODES, [K_DMR_LIST] = D_IDS | D_TARGETS,
		[K_AES] = D_IDS | D_TARGETS, [K_AES_BASE] = D_IDS | D_TARGETS, [K_NXDN] = D_IDS | D_TARGETS | D_CODES,
		[K_P25] = D_IDS | D_TARGETS | D_CODES, [K_YSF] = D_IDS | D_CODES, [K_M17] = D_IDS | D_TARGETS | D_CODES,
		[K_DSTAR] = D_IDS | D_TARGETS,
	};
	for (unsigned other = 0; other <= D_CODES; other = other == 0 ? 1 : other * 2) {
		if (!image_make(other))
			return false;
		for (uint8_t k = K_FM; k < K_HOME; k++)
			spawn(S_SELECT, k, F_NONE, 0, &r[other * K_END + k]);
		reap(true);
		for (uint8_t k = K_FM; k < K_HOME; k++) {
			bool differs = r[other * K_END + k].first.sum != r[k].first.sum;
			if (differs != ((has[k] & other) != 0)) {
				printf("FAIL %s: another codeplug (%u) reads as %s\n", kind_name[k], other, differs ? "different" : "the same");
				failures++;
			}
		}
	}
	return image_make(0);
}

// EXPECTED FAILURES: the faults of today, per place, kind and way to fail. W: something else was sent, or for an
// emergency call nothing. S: after the flash read again, PTT still did not do what it does without a fault. A mark
// that has gone comes out in the same change as the fix
enum { W = 1, S = 2 };
typedef struct { uint8_t once, from; } known_t;
static const known_t known[S_END][N_P25T + 1] = {
	[S_START] = {
		[K_FM] = { W | S, W | S }, [K_DMR] = { W | S, W | S }, [K_DMR_LIST] = { W | S, W | S },
		[K_AES] = { W | S, W | S }, [K_AES_BASE] = { W | S, W | S }, [K_NXDN] = { W | S, W | S },
		[K_P25] = { W | S, W | S }, [K_P25_ENC] = { W | S, W | S }, [K_YSF] = { W | S, W | S },
		[K_M17] = { W | S, W | S }, [K_DSTAR] = { W | S, W | S },
	},
	[S_SELECT] = {
		[K_DMR] = { W | S, W | S }, [K_DMR_LIST] = { W | S, W | S }, [K_AES] = { W | S, S },
		[K_AES_BASE] = { W | S, W | S }, [K_NXDN] = { W | S, W | S }, [K_P25] = { W | S, W | S },
		[K_P25_ENC] = { W, W }, [K_YSF] = { W | S, W | S }, [K_M17] = { W | S, W | S },
		[K_DSTAR] = { W | S, S },
	},
	[S_VFO] = {
		[K_AES] = { S, S }, [K_AES_BASE] = { S, S }, [K_NXDN] = { W | S, S }, [K_P25] = { W | S, W | S },
		[K_P25_ENC] = { W | S, W | S }, [K_YSF] = { W | S, W | S }, [K_M17] = { W | S, W | S },
	},
	[S_SCAN] = {
		[K_FM] = { W | S, W | S }, [K_DMR] = { W | S, W | S }, [K_DMR_LIST] = { W | S, W | S },
		[K_AES] = { W | S, W | S }, [K_AES_BASE] = { W | S, W | S }, [K_NXDN] = { W | S, W | S },
		[K_P25] = { W | S, W | S }, [K_P25_ENC] = { W | S, W | S }, [K_YSF] = { W | S, W | S },
		[K_M17] = { W | S, W | S }, [K_DSTAR] = { W | S, W | S },
	},
	[S_T3] = {
		[K_FM] = { W | S, W | S }, [K_DMR] = { W | S, W | S }, [K_DMR_LIST] = { W | S, W | S },
		[K_AES] = { W | S, S }, [K_AES_BASE] = { W | S, W | S },
	},
	[S_EMERGENCY] = {
		[K_AES] = { W | S, W | S }, [K_AES_BASE] = { W | S, W | S },
	},
	[S_START_EM] = {
		[K_DMR] = { W | S, W | S }, [K_AES_BASE] = { W | S, W | S },
	},
	[S_KEYRING] = {
		[K_NXDN] = { W | S, W | S },
	},
	[S_TRUNK] = {
		[N_T3] = { W | S, W | S }, [N_P25T] = { W | S, W | S },
	},
};

static const char *kind_label(uint8_t step, uint8_t kind)
{
	return step != S_TRUNK ? kind_name[kind] : kind == N_T3 ? "DMR Tier III" : "P25 trunked";
}

int main(int argc, char **argv)
{
	bool strict = false, list = false, full = false;
	for (int i = 1; i < argc; i++) {
		strict |= strcmp(argv[i], "--strict") == 0;
		list |= strcmp(argv[i], "--list") == 0;
		full |= strcmp(argv[i], "--full") == 0;
	}
	cpus = sysconf(_SC_NPROCESSORS_ONLN);
	cpus = cpus < 1 ? 1 : cpus;
	#define MAX_READS	8192u
	const size_t rlen = (size_t)MAX_READS * sizeof(result_t);
	image = mmap(NULL, FLASH_SIZE, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
	result_t *r = mmap(NULL, rlen, PROT_READ | PROT_WRITE, MAP_SHARED | MAP_ANON, -1, 0);
	if (image == MAP_FAILED || r == MAP_FAILED)
		return 1;
	if (argc == 6 && strcmp(argv[1], "--one") == 0) {
		uint8_t step = (uint8_t)atoi(argv[2]);
		if (!image_make(step == S_KEYRING ? D_KEYRING : 0))
			return 1;
		flt.log = true;
		one(step, (uint8_t)atoi(argv[3]), (uint8_t)atoi(argv[4]), (uint32_t)atoi(argv[5]), r);
		printf("ch=%u calls=%d hz=%u deny=%u sum=%08x | calls=%d hz=%u deny=%u sum=%08x\n", r->first.number, r->first.tx_calls,
		       r->first.hz, r->first.deny, r->first.sum, r->second.tx_calls, r->second.hz, r->second.deny, r->second.sum);
		return failures != 0;
	}
	if (!notices(r))
		return 1;
	static const char *const mode_name[] = { "", "once", "from" };
	unsigned cases = 0, expected = 0, all[V_N] = { 0 };
	for (uint8_t step = 0; step < S_END; step++) {
		if (step >= S_KEYRING && !image_make(step == S_KEYRING ? D_KEYRING : 0))
			return 1;
		for (uint8_t k = K_FM; k <= N_P25T; k++) {
			if (!step_kind(step, k))
				continue;
			memset(r, 0, 2 * sizeof *r);
			spawn(step, k, F_NONE, 0, &r[0]);
			spawn(step, k, F_NONE, 0, &r[1]);
			reap(true);
			const result_t good = r[0];
			const char *name = kind_label(step, k);
			// The run without a fault: the same each time and at each press, and sent but for the channels that never may
			bool sends = !((k == K_P25_ENC && step != S_TRUNK) || step == S_KEYRING);
			if (!good.done || good.first.sum != r[1].first.sum || good.first.sum != good.second.sum ||
			    good.reads > MAX_READS || (good.first.tx_calls != 0) != sends) {
				printf("FAIL %s, %s: the run without a fault is not as it should be\n", step_name[step], name);
				failures++;
				continue;
			}
			if (list) {
				printf("%s, %s: reads=%u calls=%d hz=%u deny=%u dst=%u src=%u opts=%02x\n", step_name[step], name, good.reads,
				       good.first.tx_calls, good.first.hz, good.first.deny, good.first.dst, good.first.src, good.first.opts);
			}
			for (uint8_t mode = F_ONCE; mode <= F_FROM; mode++) {
				unsigned v[V_N] = { 0 };
				// A neighboring start of a lasting failure ends the same way: every fourth does, --full takes all
				uint32_t stride = mode == F_FROM && !full && !list ? 4u : 1u;
				memset(r, 0, good.reads * sizeof *r);
				for (uint32_t i = 0; i < good.reads; i += stride)
					spawn(step, k, mode, i, &r[i]);
				reap(true);
				for (uint32_t i = 0; i < good.reads; i += stride) {
					const result_t *c = &r[i];
					uint8_t x = verdict(c, &good, k, step);
					bool stuck = c->second.sum != good.second.sum || c->second.tx_calls != good.second.tx_calls;
					stuck = stuck && x != V_STAYED;
					CHECK(c->done && c->hit);
					v[x]++;
					v[V_STUCK] += stuck;
					if (list && (x != V_SAME || stuck)) {
						printf("  %s, %s, %s %u %s %06x: %s%s ch=%u calls=%d hz=%u deny=%u dst=%u src=%u opts=%02x | ch=%u calls=%d hz=%u deny=%u\n",
						       step_name[step], name, mode_name[mode], i, area(c->addr), c->addr,
						       (const char *const[]){ "same", "refused", "stayed", "WRONG" }[x], stuck ? " STUCK" : "",
						       c->first.number, c->first.tx_calls, c->first.hz, c->first.deny, c->first.dst, c->first.src,
						       c->first.opts, c->second.number, c->second.tx_calls, c->second.hz, c->second.deny);
					}
				}
				unsigned wrong = v[V_WRONG] + (step == S_EMERGENCY || step == S_START_EM ? v[V_REFUSED] : 0);
				uint8_t got = (uint8_t)((wrong != 0 ? W : 0) | (v[V_STUCK] != 0 ? S : 0));
				uint8_t want = mode == F_ONCE ? known[step][k].once : known[step][k].from;
				for (unsigned i = 0; i < V_N; i++)
					all[i] += v[i];
				cases += (good.reads + stride - 1u) / stride;
				expected += (got & want) != 0;
				bool bad = strict ? got != 0 : got != want;
				failures += bad;
				if (bad || list) {
					printf("%s%s, %s, reads failing %s: %u same, %u refused, %u stayed, %u wrong; %u not back%s\n",
					       bad ? "FAIL " : "", step_name[step], name, mode_name[mode], v[V_SAME], v[V_REFUSED], v[V_STAYED],
					       v[V_WRONG], v[V_STUCK], !bad || strict ? "" : (got & ~want) != 0 ? " (not in known[])" :
					       " (fixed: take its mark out of known[])");
				}
			}
		}
	}
	printf("%u cases: %u as without a fault, %u refused, %u on the old channel, %u wrong; %u not back when the flash read "
	       "again\n", cases, all[V_SAME], all[V_REFUSED], all[V_STAYED], all[V_WRONG], all[V_STUCK]);
	if (expected != 0)
		printf("EXPECTED FAILURES: %u places with known faults (known[]); --strict fails on them\n", expected);
	printf(failures ? "%d failures\n" : "unread PTT tests passed\n", failures);
	return failures != 0;
}
