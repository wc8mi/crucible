// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// D-STAR on a channel, the radio core's side (radio_dstar.h). The shape is radio_m17.c's; the voice is P25's path
// with the 2400 bit/s decoder, as YSF VW uses P25's path for its IMBE frames (radio_ysf.c)
#include "config.h"
#if CONFIG_DSTAR	// the whole file
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "board.h"
#include "radio/radio_dstar.h"
#include "radio/radio_bands.h"
#include "dstar/dstar_engine.h"
#include "dstar/dstar_codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "p25/p25Voice.h"

#define LOAD(x)		__atomic_load_n(&(x), __ATOMIC_ACQUIRE)
#define STORE(x, v)	__atomic_store_n(&(x), (v), __ATOMIC_RELEASE)

// The voice path's frames a burst brings at once (p25VoiceBegin2400 prime): the framer hands frames over one at a
// time, 20 ms apart, so a short lead covers the provider's chunks
#define DSTAR_VOICE_PRIME	4u

static dstar_engine_t *eng;		// while running
static radio_dstar_stats_t stats;
static dstar_engine_stats_t eng_base;	// the engine's counters already counted (they restart with it)
static p25_voice_stats_t voice_base;
static uint32_t calls_base, chunks_base;
static bool dprs;			// the radio record's D-PRS setting

// The caller's position from D-PRS, written by the provider's task and read by the radio task: a sequence count, odd
// while it is written
static uint32_t pos_seq;
static int32_t pos_lat, pos_lon;
static bool pos_ok;
static uint32_t pos_count;
#if CONFIG_APRS && CONFIG_POSITION
static char pos_src[RADIO_DSTAR_CALL + 1];	// the call's MY, for a GPS-A line's source (provider's task)
#endif

void radio_dstar_init(void)
{
	eng = NULL;
	dprs = false;
}

void radio_dstar_reload(void)
{
	dstar_radio_t r;

	dstar_radio_load(&r);
	dprs = r.dprs;
}

uint32_t radio_dstar_fit(void)
{
	return board.air != NULL ? dstar_engine_fit(board.air) : 0;
}

bool radio_dstar_fits(void)
{
	return (radio_dstar_fit() & AIR_FIT_RX) != 0;
}

bool radio_dstar_take(channel_t *ch)
{
	if (ch->kind != CODEPLUG_KIND_DSTAR || !radio_dstar_fits() || radio_listen_band(ch->rx_hz))
		return false;
	ch->mode = RADIO_MODE_DSTAR;
	ch->bw = RADIO_BW_12K5;
	return true;
}

bool radio_dstar_receives(void)
{
	return radio_dstar_fits();
}

// A header field as text: trailing spaces dropped
static void field(char *out, const uint8_t *b, unsigned n)
{
	while (n > 0 && b[n - 1] == ' ')
		n--;
	memcpy(out, b, n);
	out[n] = '\0';
}

// ── Voice and D-PRS. The hooks run in the provider's task, the only one feeding p25Voice while D-STAR runs ──
#if CONFIG_RX_AGC
// The caller for the receive AGC's memory: its MY folded to a number
static uint32_t caller_key(const dstar_call_t *c)
{
	uint32_t k = 2166136261u;

	if (!c->have_header)
		return 0;
	for (unsigned i = 0; i < DSTAR_CALL_CHARS; i++)
		k = (k ^ c->h.my[i]) * 16777619u;
	return k;
}
#endif

static void caller(const dstar_call_t *c)
{
#if CONFIG_RX_AGC
	p25VoiceRxIdentity(caller_key(c), 0);
#endif
#if CONFIG_APRS && CONFIG_POSITION
	if (c->have_header)
		field(pos_src, c->h.my, DSTAR_CALL_CHARS);
#else
	(void)c;
#endif
}

static void v_start(const dstar_call_t *c, void *ctx)
{
	(void)ctx;
#if CONFIG_APRS && CONFIG_POSITION
	pos_src[0] = '\0';
#endif
	STORE(pos_ok, false);
	p25VoiceHooks()->rx_start(NULL, NULL);
	caller(c);
}

static void v_update(const dstar_call_t *c, void *ctx)
{
	(void)ctx;
	caller(c);
}

static void v_voice(const uint8_t voice[DSTAR_VOICE_BYTES], bool first, void *ctx)
{
	uint8_t b[P25_IMBE_BYTES];	// the path copies a P25 frame's bytes: the 2400 bit/s frame in the first 9

	(void)first;
	(void)ctx;
	memcpy(b, voice, DSTAR_VOICE_BYTES);
	memset(b + DSTAR_VOICE_BYTES, 0, sizeof b - DSTAR_VOICE_BYTES);
	p25VoiceHooks()->rx_voice(b, 0, NULL);
}

static void v_end(void *ctx)
{
	(void)ctx;
	p25VoiceHooks()->rx_end(NULL);
}

static void v_data(const uint8_t *line, unsigned n, void *ctx)
{
	(void)ctx;
#if CONFIG_APRS && CONFIG_POSITION
	int32_t lat, lon;
	uint32_t s;

	if (!LOAD(dprs) || pos_src[0] == '\0' || dstar_position_parse(line, n, pos_src, &lat, &lon) != DSTAR_POS_FIX)
		return;
	s = LOAD(pos_seq);
	STORE(pos_seq, s + 1u);
	pos_lat = lat;
	pos_lon = lon;
	STORE(pos_seq, s + 2u);
	STORE(pos_ok, true);
	STORE(pos_count, LOAD(pos_count) + 1u);
#else
	(void)line;
	(void)n;
#endif
}

static const dstar_engine_hooks_t voice_hooks = { v_start, v_update, v_voice, v_end, v_data, NULL };

// The memory: 8-aligned and large enough, else none
static void *mem_get(void *(*get)(size_t *), size_t need)
{
	size_t len = 0;
	void *m = get(&len);

	if (m == NULL || len < need || ((uintptr_t)m & 7u) != 0)
		return NULL;
	return m;
}

bool radio_dstar_begin(void)
{
	p25_voice_mem_t *vm;

	radio_dstar_end();
	stats.begins++;
	radio_dstar_reload();
	eng = mem_get(radio_dstar_engine_mem, sizeof(dstar_engine_t));
	vm = mem_get(radio_dstar_voice_mem, sizeof(p25_voice_mem_t));
	if (eng == NULL || vm == NULL || board.air == NULL || dstar_engine_fit(board.air) == 0) {
		eng = NULL;
		stats.begin_fails++;
		return false;
	}
	p25VoiceBegin2400(vm, DSTAR_VOICE_PRIME, RX_AGC_P25);	// before the engine: its first call may come at once
	STORE(pos_ok, false);
	if (!dstar_engine_begin(eng, board.air, &voice_hooks, NULL)) {
		p25VoiceEnd();
		eng = NULL;
		stats.begin_fails++;
		return false;
	}
	memset(&eng_base, 0, sizeof eng_base);
	p25VoiceGetStats(&voice_base);	// its counters run on across begins: what moved from here
	calls_base = 0;
	chunks_base = 0;
	return true;
}

void radio_dstar_end(void)
{
	if (eng == NULL)
		return;
	dstar_engine_end(eng);	// the provider closed: no hook runs after this
	p25VoiceEnd();		// the stream stops
	eng = NULL;
}

bool radio_dstar_running(void)
{
	return eng != NULL;
}

bool radio_dstar_streaming(void)
{
	return eng != NULL && p25VoiceStreaming();
}

void radio_dstar_retuned(void)
{
	if (eng != NULL)
		dstar_engine_retuned(eng);
}

// The engine's and the voice path's counters into ours; the engine's restart with it, so ours add what moved
static void count(const dstar_engine_view_t *ev)
{
	const dstar_engine_stats_t *e = &ev->stats;
	uint32_t chunks = eng->av.session.stats.rx_chunks;
	p25_voice_stats_t v;

	stats.air.rx_calls += ev->rx_calls - calls_base;
	stats.air.rx_chunks += chunks - chunks_base;
	calls_base = ev->rx_calls;
	chunks_base = chunks;
#define ADD(f) stats.f += e->f - eng_base.f
	ADD(headers); ADD(hdr_fail); ADD(hdr_fixed); ADD(late); ADD(frames); ADD(ends); ADD(lost);
#undef ADD
	eng_base = *e;
	p25VoiceGetStats(&v);
	stats.v_frames += v.rx_frames - voice_base.rx_frames;
	stats.v_bad += v.rx_bad - voice_base.rx_bad;
	stats.v_bits += v.rx_bit_errors - voice_base.rx_bit_errors;
	stats.v_concealed += v.rx_concealed - voice_base.rx_concealed;
	stats.v_underruns += v.rx_underruns - voice_base.rx_underruns;
	stats.v_overflows += v.rx_overflows - voice_base.rx_overflows;
	voice_base = v;
	stats.positions = LOAD(pos_count);
}

// The caller's position, if one came in this call (radio task)
static bool position(int32_t *lat, int32_t *lon)
{
	for (int tries = 0; tries < 4; tries++) {
		uint32_t s = LOAD(pos_seq);

		if (!LOAD(pos_ok))
			return false;
		if (s & 1u)
			continue;
		*lat = pos_lat;
		*lon = pos_lon;
		if (LOAD(pos_seq) == s)
			return true;
	}
	return false;
}

bool radio_dstar_poll(radio_dstar_view_t *v)
{
	dstar_engine_view_t ev;
	radio_dstar_view_t n;

	if (eng == NULL) {
		n = *v;		// the last call heard stays
		n.flags &= (uint8_t)(RADIO_DSTAR_LATE | RADIO_DSTAR_HDR | RADIO_DSTAR_RPT | RADIO_DSTAR_POS);
	} else {
		p25VoicePoll();
		dstar_engine_view(eng, &ev);
		count(&ev);
		memset(&n, 0, sizeof n);
		n.flags = RADIO_DSTAR_ON;
		if (ev.rx_active) {
			n.flags |= RADIO_DSTAR_RX;
			if (ev.rx_played)
				n.flags |= RADIO_DSTAR_PLAYED;
		}
		if (ev.rx.late)
			n.flags |= RADIO_DSTAR_LATE;
		if (ev.rx.have_header) {
			n.flags |= RADIO_DSTAR_HDR;
			if (ev.rx.h.flags[0] & DSTAR_FLAG_REPEATER)
				n.flags |= RADIO_DSTAR_RPT;
			field(n.my, ev.rx.h.my, DSTAR_CALL_CHARS);
			field(n.suffix, ev.rx.h.suffix, DSTAR_SUFFIX_CHARS);
			field(n.ur, ev.rx.h.ur, DSTAR_CALL_CHARS);
			field(n.rpt1, ev.rx.h.rpt1, DSTAR_CALL_CHARS);
			field(n.rpt2, ev.rx.h.rpt2, DSTAR_CALL_CHARS);
		}
		memcpy(n.msg, ev.rx.msg, sizeof n.msg);
		n.msg[RADIO_DSTAR_MSG] = '\0';
		if (dprs && position(&n.lat_e7, &n.lon_e7))
			n.flags |= RADIO_DSTAR_POS;
	}
	n.fit = (uint16_t)radio_dstar_fit();
	bool changed = memcmp(&n, v, sizeof n) != 0;
	*v = n;
	return changed;
}

// ── Transmit: none (stage 1). The provider opens for receive only, and PTT is refused before anything is queued ──
static bool dstar_no_tx(void)
{
	return true;
}

static bool dstar_tx_false(void)
{
	return false;
}

static void dstar_tx_none(void)
{
}

static uint8_t dstar_tx_state(void)
{
	return (uint8_t)AIR_TX_IDLE;
}

const radio_air_ops_t radio_dstar_air = {
	radio_dstar_running, dstar_no_tx, dstar_tx_false, dstar_tx_false, dstar_tx_none, dstar_tx_none, dstar_tx_state,
	dstar_tx_none,
};

void radio_dstar_stats(radio_dstar_stats_t *out)
{
	*out = stats;
}

void radio_dstar_reset_stats(void)
{
	memset(&stats, 0, sizeof stats);
	STORE(pos_count, 0u);
}

#endif	// CONFIG_DSTAR
