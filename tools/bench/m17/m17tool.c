// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// M17 bench tool on the firmware's own code: the frames, addresses and call layer of core/m17 and the framer of
// core/air, built for the host. tools/bench/m17tool.py is its front end; this program writes JSON lines on stdout.
// Voice is Codec 2 3200 frames as files of 8-byte frames (c2enc's raw output), never audio.
//
//   m17tool gen OUT.dibits SRC DST CAN VOICE.c2	a voice transmission as the transmit path builds it: preamble,
//							LSF, a stream frame per two Codec 2 frames, the last with
//							FN's end bit, EoT. DST "ALL" is broadcast
//   m17tool decode IN.dibits [OUT.c2] [--unpacked]	symbols through the framer and the call layer; OUT.c2 gets
//							the Codec 2 frames the calls carried, in order
//
// Dibit files: four symbols to a byte, the first in bits 7-6; 01 = +3, 00 = +1, 10 = -1, 11 = -3 (hal/hal_air.h),
// which is M17's own mapping, so a bitstream file (m17-mod -b) reads as it is.
// --unpacked: one symbol a byte, in its low two bits.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "air/air_framer.h"
#include "air/air_syms.h"
#include "m17/m17.h"
#include "m17/m17_call.h"

static void die(const char *msg, const char *arg)
{
	fprintf(stderr, "m17tool: %s%s%s\n", msg, arg ? " " : "", arg ? arg : "");
	exit(2);
}

static uint8_t *read_file(const char *path, size_t *len)
{
	FILE *f = fopen(path, "rb");
	uint8_t *raw = NULL;
	size_t cap = 0, n = 0, r;

	if (!f)
		die("can't open", path);
	do {
		if (n == cap) {
			cap = cap ? 2 * cap : 1 << 16;
			raw = realloc(raw, cap);
			if (!raw)
				die("out of memory", NULL);
		}
		r = fread(raw + n, 1, cap - n, f);
		n += r;
	} while (r);
	fclose(f);
	*len = n;
	return raw;
}

static uint8_t *read_syms(const char *path, int unpacked, size_t *nsyms)
{
	size_t n;
	uint8_t *raw = read_file(path, &n), *s;

	if (unpacked) {
		for (size_t i = 0; i < n; i++)
			raw[i] &= 3;
		*nsyms = n;
		return raw;
	}
	s = malloc(4 * n + 1);
	if (!s)
		die("out of memory", NULL);
	for (size_t i = 0; i < 4 * n; i++)
		s[i] = (uint8_t)((raw[i / 4] >> (6 - 2 * (i & 3))) & 3);
	free(raw);
	*nsyms = 4 * n;
	return s;
}

static m17_call_rx_t g_call;
static air_framer_t g_fr;
static FILE *g_voice;
static uint32_t g_voice_out, g_last_fn = 0xFFFFu;

static void call_json(const char *ev, const m17_call_t *c)
{
	char src[M17_CALL_TEXT], dst[M17_CALL_TEXT];

	m17_addr_decode(c->src, src);
	m17_addr_decode(c->dst, dst);
	printf("{\"ev\":\"%s\",\"src\":\"%s\",\"dst\":\"%s\",\"type\":%u,\"can\":%u,\"late\":%s,\"text\":\"%s\"}\n", ev,
	       src, dst, c->type, c->can, c->late ? "true" : "false", c->text);
}

static void on_start(const m17_call_t *c, void *ctx) { (void)ctx; call_json("call_start", c); }
static void on_update(const m17_call_t *c, void *ctx) { (void)ctx; call_json("call_update", c); }
static void on_voice(const uint8_t payload[M17_STREAM_BYTES], uint16_t fn, void *ctx)
{
	(void)ctx;
	g_voice_out++;
	g_last_fn = fn;
	if (g_voice && fwrite(payload, 1, M17_STREAM_BYTES, g_voice) != M17_STREAM_BYTES)
		die("can't write voice", NULL);
}
static void on_end(void *ctx) { (void)ctx; printf("{\"ev\":\"call_end\",\"last_fn\":%u}\n", g_last_fn); }

static const m17_call_sink_t sink = { on_start, on_update, on_voice, on_end };

static int cmd_decode(const char *in, const char *voice, int unpacked)
{
	static uint8_t frame[M17_FRAME_BYTES];
	uint8_t hard[AIR_CHUNK_SYMS_MAX / 4], z = 0;
	size_t n;
	uint8_t *s = read_syms(in, unpacked, &n);
	air_chunk_t c;

	if (voice && !(g_voice = fopen(voice, "wb")))
		die("can't write", voice);
	m17_call_rx_init(&g_call, &sink, NULL);
	air_framer_init(&g_fr, &m17_air_mode, &g_call, frame, NULL, M17_FRAME_SYMS);
	for (size_t at = 0; at < n; at += AIR_CHUNK_SYMS_MAX) {
		uint16_t k = (uint16_t)(n - at < AIR_CHUNK_SYMS_MAX ? n - at : AIR_CHUNK_SYMS_MAX);

		memset(&c, 0, sizeof c);
		for (uint16_t i = 0; i < k; i++)
			air_sym_put(hard, i, s[at + i]);
		c.t_us = (uint32_t)(((uint64_t)at * 1000000u) / m17_air_mode.profile.sym_rate);
		c.nsyms = k;
		c.sync_at = -1;
		c.flags = at ? 0 : AIR_CHUNK_GAP;
		c.hard = hard;
		air_framer_rx(&g_fr, &c);
	}
	// The end of the input is the end of the signal
	memset(&c, 0, sizeof c);
	c.nsyms = 1;
	c.sync_at = -1;
	c.flags = AIR_CHUNK_GAP | AIR_CHUNK_NO_SIGNAL;
	c.hard = &z;
	air_framer_rx(&g_fr, &c);
	if (g_voice)
		fclose(g_voice);
	const m17_call_stats_t *st = &g_call.stats;

	printf("{\"ev\":\"stats\",\"syms\":%zu,\"framer\":{\"syncs\":%u,\"frames\":%u},\"call\":{\"calls\":%u,"
	       "\"lsf_ok\":%u,\"lsf_fail\":%u,\"lich_ok\":%u,\"lich_fail\":%u,\"frames\":%u,\"fn_gaps\":%u,"
	       "\"fec_bits\":%u,\"eot\":%u,\"packets\":%u,\"held\":%u},\"voice_out\":%u}\n", n, g_fr.stats.syncs,
	       g_fr.stats.frames, st->calls, st->lsf_ok, st->lsf_fail, st->lich_ok, st->lich_fail, st->frames,
	       st->fn_gaps, st->fec_bits, st->eot, st->packets, st->held, g_voice_out);
	free(s);
	return 0;
}

static uint64_t addr(const char *s)
{
	uint64_t a;

	if (!m17_addr_dest(s, strlen(s), &a))
		die("bad address", s);
	return a;
}

static int cmd_gen(const char *out, const char *src, const char *dst, int can, const char *voice)
{
	static m17_call_tx_t tx;
	// Codec 2 3200 on silence (core/m17/m17_voice.c, m17_voice_silence)
	static const uint8_t silence[M17_VOICE_FRAME_BYTES] = { 0x01, 0x00, 0x09, 0x43, 0x9C, 0xE4, 0x21, 0x08 };
	m17_tx_id_t id = { .src = addr(src), .dst = addr(dst), .can = (uint8_t)can };
	size_t nv, at = 0, total = 0;
	uint8_t *v = read_file(voice, &nv), byte = 0;
	uint16_t first;
	FILE *f = fopen(out, "wb");

	if (!f)
		die("can't write", out);
	if (can < 0 || can > 15)
		die("CAN is 0-15", NULL);
	nv -= nv % M17_VOICE_FRAME_BYTES;
	m17_call_tx_begin(&tx, &id);
	while (!m17_call_tx_done(&tx) && total < 40000000u) {
		uint16_t n = m17_call_tx_ready(&tx, &first);

		if (!n) {
			if (at < nv) {
				if (!m17_call_tx_voice(&tx, v + at))
					die("voice frame refused", NULL);
				at += M17_VOICE_FRAME_BYTES;
			} else {
				m17_call_tx_end(&tx, silence);
			}
			continue;
		}
		for (uint16_t i = 0; i < n; i++, total++) {
			byte = (uint8_t)(byte << 2 | air_sym_get(m17_call_tx_syms(&tx), (uint16_t)(first + i)));
			if ((total & 3) == 3)
				fputc(byte, f);
		}
		m17_call_tx_sent(&tx, n);
	}
	fclose(f);
	free(v);
	printf("{\"ev\":\"gen\",\"syms\":%zu,\"voice\":%zu,\"frames\":%u}\n", total, at / M17_VOICE_FRAME_BYTES,
	       tx.frames);
	return 0;
}

int main(int argc, char **argv)
{
	if (argc == 7 && !strcmp(argv[1], "gen"))
		return cmd_gen(argv[2], argv[3], argv[4], atoi(argv[5]), argv[6]);
	if (argc >= 3 && !strcmp(argv[1], "decode")) {
		int unpacked = !strcmp(argv[argc - 1], "--unpacked");
		const char *voice = argc - unpacked > 3 ? argv[3] : NULL;

		return cmd_decode(argv[2], voice, unpacked);
	}
	fprintf(stderr, "usage: m17tool gen OUT SRC DST CAN VOICE.c2 | decode IN [OUT.c2] [--unpacked]"
			"  (tools/bench/m17tool.py)\n");
	return 2;
}
