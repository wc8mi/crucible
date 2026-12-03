// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// D-STAR DV receive (core/dstar): the FCS against the X.25 check value, the coded header against the source fork's
// encoder (CREDITS.md) bit for bit and decoded through bit errors and erasures, the voice frame's slow data, and a
// call's stream: from its header, joined late with the header read from the slow data, the message, D-PRS lines, the
// end pattern; and the voice: the mbe2400 frame read in D-STAR's channel order gives mbelib's 49 bits.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dstar/dstar.h"
#include "fec/golay.h"
#include "mbe/mbe2400.h"

static int failures, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t rng_state = 0xD57A2;
static uint32_t rng(void)
{
	rng_state ^= rng_state << 13;
	rng_state ^= rng_state >> 17;
	rng_state ^= rng_state << 5;
	return rng_state;
}

static void flip(uint8_t *b, unsigned at)
{
	b[at / 8] ^= (uint8_t)(1u << (at % 8));
}

static dstar_header_t header(const char *my, const char *ur, bool repeater)
{
	dstar_header_t h;

	memset(&h, ' ', sizeof h);
	memset(h.flags, 0, sizeof h.flags);
	h.flags[0] = repeater ? DSTAR_FLAG_REPEATER : 0;
	memcpy(h.rpt2, repeater ? "W1AW   G" : "DIRECT  ", 8);
	memcpy(h.rpt1, repeater ? "W1AW   B" : "DIRECT  ", 8);
	memcpy(h.ur, ur, strlen(ur));
	memcpy(h.my, my, strlen(my));
	memcpy(h.suffix, "ID51", 4);
	return h;
}

// The source fork's dstar_header_encode (src/dstar/dv_frame.c at f72c12b, its own hard-decision code, used on air
// against MMDVM) for header("N0CALL", "CQCQCQ", true)
static const uint8_t FORK_AIR[DSTAR_HDR_AIR_BYTES] = {
	0xFC, 0xCB, 0xDB, 0x81, 0x2C, 0xFC, 0x7B, 0x10, 0xB2, 0x50, 0xE1, 0xD7,
	0xBA, 0xE0, 0xA9, 0x44, 0x0B, 0x22, 0x71, 0xF6, 0x01, 0x12, 0xCC, 0x36,
	0x5E, 0x70, 0xB3, 0x82, 0x27, 0xC4, 0x27, 0xB4, 0xCC, 0x03, 0xDE, 0x4C,
	0x3D, 0x98, 0x1D, 0xB0, 0x02, 0x7D, 0xC2, 0xA3, 0x63, 0x29, 0x4F, 0xF8,
	0x93, 0x3C, 0x67, 0xFF, 0x0C, 0xA1, 0xDC, 0x77, 0xF0, 0xEE, 0x6C, 0x42,
	0xDB, 0xAB, 0x72, 0xA1, 0x7E, 0x22, 0x05, 0x07, 0x92, 0xBB, 0xCF, 0x09,
	0x16, 0x56, 0x84, 0xC0, 0x0F, 0x76, 0x1B, 0x46, 0x4B, 0xBE, 0x00,
};

static void test_fcs(void)
{
	uint8_t raw[DSTAR_HDR_FCS_BYTES];
	dstar_header_t h = header("N0CALL", "CQCQCQ", true), o;

	CHECK(dstar_fcs((const uint8_t *)"123456789", 9) == 0x906E, "the X.25 check value: %04x",
	      dstar_fcs((const uint8_t *)"123456789", 9));
	dstar_header_pack(&h, raw);
	CHECK(raw[39] == 0xBA && raw[40] == 0x54, "the header's FCS, low byte first: %02x %02x", raw[39], raw[40]);
	CHECK(dstar_header_unpack(raw, &o) && !memcmp(&h, &o, sizeof h), "unpacked");
	raw[12] ^= 0x04;
	CHECK(!dstar_header_unpack(raw, &o), "a changed byte fails the FCS");
}

static void test_header(void)
{
	static dstar_hdr_work_t w;
	dstar_header_t h = header("N0CALL", "CQCQCQ", true), o;
	uint8_t air[DSTAR_HDR_AIR_BYTES], bad[DSTAR_HDR_AIR_BYTES];
	int8_t soft[DSTAR_HDR_CODED];
	int ok[3] = { 0 }, fixed;
	const int trials = 200;

	dstar_header_encode(&h, air);
	CHECK(!memcmp(air, FORK_AIR, sizeof air), "the coded header as the source fork sends it");
	memset(&o, 0, sizeof o);
	CHECK(dstar_header_decode_bits(air, &w, &o) == 0 && !memcmp(&h, &o, sizeof h), "decoded clean");

	// Errors spread by the interleaver: the K = 3 code (free distance 5) takes isolated ones
	for (int t = 0; t < trials; t++) {
		h = header(t & 1 ? "KF8S" : "WC8MI", t & 2 ? "CQCQCQ" : "W1AW  L", t & 4);
		dstar_header_encode(&h, air);
		for (int k = 0; k < 3; k++) {
			// 1 %, 3 % and 5 % of the 660 bits
			static const unsigned errs[3] = { 7, 20, 33 };

			memcpy(bad, air, sizeof bad);
			for (unsigned e = 0; e < errs[k]; e++)
				flip(bad, rng() % DSTAR_HDR_CODED);
			fixed = dstar_header_decode_bits(bad, &w, &o);
			if (fixed >= 0 && !memcmp(&h, &o, sizeof h))
				ok[k]++;
			else
				CHECK(fixed < 0, "trial %d: a wrong header passed the FCS", t);
		}
	}
	printf("header decoded at 1 %% / 3 %% / 5 %% bit errors: %d / %d / %d of %d\n", ok[0], ok[1], ok[2], trials);
	CHECK(ok[0] == trials, "1 %%: %d of %d", ok[0], trials);
	CHECK(ok[1] >= trials * 85 / 100, "3 %%: %d of %d", ok[1], trials);
	CHECK(ok[2] >= trials * 40 / 100, "5 %%: %d of %d", ok[2], trials);

	// Soft values: one bit in twenty erased, one in twenty weak and wrong, outvoted by the strong right ones. Chosen
	// at random: a pattern with a period of 7 or 4 lines up with the interleaver's rows (28 bits) into a burst
	h = header("N0CALL", "CQCQCQ", false);
	dstar_header_encode(&h, air);
	for (unsigned a = 0; a < DSTAR_HDR_CODED; a++) {
		int v = (air[a / 8] >> (a % 8)) & 1u ? 96 : -96;

		uint32_t r = rng() % 20;

		soft[a] = (int8_t)(r == 0 ? 0 : r == 1 ? -v / 8 : v);
	}
	fixed = dstar_header_decode(soft, &w, &o);
	CHECK(fixed > 0 && !memcmp(&h, &o, sizeof h), "soft, with erasures: %d", fixed);
	soft[5] = -128;
	CHECK(dstar_header_decode(soft, &w, &o) >= 0 && !memcmp(&h, &o, sizeof h), "-128 taken as -127");

	// Noise is no header
	for (unsigned i = 0; i < sizeof bad; i++)
		bad[i] = (uint8_t)rng();
	CHECK(dstar_header_decode_bits(bad, &w, &o) < 0, "random bits fail the FCS");
}

static void test_frame(void)
{
	static const uint8_t voice[DSTAR_VOICE_BYTES] = { 1, 2, 3, 4, 5, 6, 7, 8, 9 };
	uint8_t f[DSTAR_FRAME_BYTES], v[DSTAR_VOICE_BYTES], slow[DSTAR_SLOW_BYTES];
	static const uint8_t data[DSTAR_SLOW_BYTES] = { 0x41, 'A', 'B' };

	dstar_frame_encode(f, voice, data, 0);
	CHECK(f[9] == 0x55 && f[10] == 0x2D && f[11] == 0x16, "frame 0 carries the data sync");
	CHECK(dstar_frame_decode(f, v, slow) && !memcmp(v, voice, sizeof v) && !slow[0], "and is read as one");
	dstar_frame_encode(f, voice, data, 22);
	CHECK(f[9] == (0x41 ^ 0x70) && f[10] == ('A' ^ 0x4F) && f[11] == ('B' ^ 0x93), "slow data scrambled");
	CHECK(!dstar_frame_decode(f, v, slow) && !memcmp(slow, data, sizeof slow), "and read back");
	memcpy(f, dstar_end_pattern, 6);
	CHECK(dstar_end_errs(f) == 0, "the end pattern");
	flip(f, 3);
	flip(f, 40);
	CHECK(dstar_end_errs(f) == 2, "two errors in it");
}

// --- The voice ---

// D-STAR's channel order for the four AMBE words, each from its most significant bit, as positions in octets numbered
// most significant bit first (the source fork's src/dstar/ambe_wire.c at f72c12b, Copyright (c) 2026 lyra XE1POC,
// GPL-3.0-or-later), which that file verified against DSD's interleaver (include/dstar_const.h, 59423fa):
//
// Copyright (C) 2010 DSD Author
//
// Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby
// granted, provided that the above copyright notice and this permission notice appear in all copies.
//
// THE SOFTWARE IS PROVIDED "AS IS" AND ISC DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED
// WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL ISC BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR
// CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF
// CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS
// SOFTWARE.
static const uint8_t DSD_POS[4][24] = {
	{ 0, 6, 12, 18, 24, 30, 36, 42, 48, 54, 60, 66, 1, 7, 13, 19, 25, 31, 37, 43, 49, 55, 61, 67 },
	{ 2, 8, 14, 20, 26, 32, 38, 44, 50, 56, 62, 68, 3, 9, 15, 21, 27, 33, 39, 45, 51, 57, 63 },
	{ 69, 4, 10, 16, 22, 28, 34, 40, 46, 52, 58 },
	{ 64, 70, 5, 11, 17, 23, 29, 35, 41, 47, 53, 59, 65, 71 },
};
static const uint8_t DSD_LEN[4] = { 24, 23, 11, 14 };

// mbelib's 49 bits (ambe3600x2400.c, mbe_decodeAmbe2400Parms; ISC, CREDITS.md): where each field's bits sit, from
// the most significant. b8's lowest bit is not sent; mbelib reads none at 24
static const uint8_t MBELIB_POS[MBE2400_FIELDS][9] = {
	{ 0, 1, 2, 3, 4, 5, 48 }, { 38, 39, 40, 41 }, { 6, 7, 8, 9, 42, 43 }, { 10, 11, 12, 13, 14, 15, 16, 44, 45 },
	{ 17, 18, 19, 20, 21, 46, 47 }, { 22, 23, 25, 26 }, { 27, 28, 29, 30 }, { 31, 32, 33, 34 }, { 35, 36, 37 },
};
static const uint8_t FIELD_BITS[MBE2400_FIELDS] = { 7, 4, 6, 9, 7, 4, 4, 4, 3 };

// A D-STAR receiver's view of a voice frame: the four words in DSD's order, C0 and C1 corrected (C1 unwhitened with
// mbelib's sequence first), as mbelib's 49 bits
static bool dsd_read(const uint8_t v[DSTAR_VOICE_BYTES], uint8_t d[49])
{
	uint32_t w[4] = { 0 }, pr;
	uint16_t c0, c1;
	unsigned k = 0;

	for (unsigned i = 0; i < 4; i++)
		for (unsigned j = 0; j < DSD_LEN[i]; j++) {
			unsigned p = DSD_POS[i][j], a = p / 8u * 8u + 7u - p % 8u;

			w[i] = w[i] << 1 | ((v[a / 8] >> (a % 8)) & 1u);
		}
	if (fec_golay24_decode(w[0], &c0) < 0)
		return false;
	pr = 16u * c0;
	for (unsigned j = 0; j < 23; j++) {
		pr = (173u * pr + 13849u) % 65536u;
		w[1] ^= (pr >> 15) << (22 - j);
	}
	if (fec_golay23_decode(w[1], &c1) < 0)
		return false;
	for (int j = 11; j >= 0; j--)
		d[k++] = (uint8_t)((c0 >> j) & 1u);
	for (int j = 11; j >= 0; j--)
		d[k++] = (uint8_t)((c1 >> j) & 1u);
	for (int j = 10; j >= 0; j--)
		d[k++] = (uint8_t)((w[2] >> j) & 1u);
	for (int j = 13; j >= 0; j--)
		d[k++] = (uint8_t)((w[3] >> j) & 1u);
	return true;
}

// The mbe2400 frame is D-STAR's voice field as sent: no adapter between the two
static void test_voice(void)
{
	int same = 0;
	const int trials = 500;

	for (int t = 0; t < trials; t++) {
		uint16_t b[MBE2400_FIELDS];
		uint8_t v[DSTAR_VOICE_BYTES], d[49];
		bool ok;

		for (unsigned i = 0; i < MBE2400_FIELDS; i++)
			b[i] = (uint16_t)(rng() & ((1u << (i == 8 ? 4 : FIELD_BITS[i])) - 1u));
		b[8] &= (uint16_t)~1u;
		mbe2400_frame_pack(b, v);
		ok = dsd_read(v, d);
		for (unsigned i = 0; ok && i < MBE2400_FIELDS; i++) {
			unsigned width = i == 8 ? 4 : FIELD_BITS[i];

			for (unsigned j = 0; j < FIELD_BITS[i]; j++)
				ok &= d[MBELIB_POS[i][j]] == ((b[i] >> (width - 1u - j)) & 1u);
		}
		same += ok;
	}
	CHECK(same == trials, "mbe2400 frames read as D-STAR: %d of %d", same, trials);
}

// --- The stream ---

static struct {
	int starts, late_starts, headers, voices, ends, messages, lines;
	dstar_header_t start_h, late_h;
	char msg[DSTAR_MSG_CHARS + 1];
	char line[DSTAR_LINE_MAX + 1];
	uint8_t last_voice;
} ev;

static void on_start(const dstar_header_t *h, void *ctx)
{
	(void)ctx;
	if (h) {
		ev.starts++;
		ev.start_h = *h;
	} else {
		ev.late_starts++;
	}
}

static void on_header(const dstar_header_t *h, void *ctx)
{
	(void)ctx;
	ev.headers++;
	ev.late_h = *h;
}

static void on_voice(const uint8_t v[DSTAR_VOICE_BYTES], void *ctx)
{
	(void)ctx;
	ev.voices++;
	ev.last_voice = v[0];
}

static void on_end(void *ctx)
{
	(void)ctx;
	ev.ends++;
}

static void on_message(const char text[DSTAR_MSG_CHARS + 1], void *ctx)
{
	(void)ctx;
	ev.messages++;
	strcpy(ev.msg, text);
}

static void on_data(const uint8_t *line, unsigned n, void *ctx)
{
	(void)ctx;
	ev.lines++;
	memcpy(ev.line, line, n);
	ev.line[n] = '\0';
}

static const dstar_stream_ops_t OPS = { on_start, on_header, on_voice, on_end, on_message, on_data };

// What a sender puts in the slow data: six-byte blocks, two frames each, ten a superframe
typedef struct {
	uint8_t b[64][6];
	unsigned n;
} plan_t;

static void plan_message(plan_t *p, const char *text)
{
	char t[DSTAR_MSG_CHARS];

	memset(t, ' ', sizeof t);
	memcpy(t, text, strlen(text));
	for (unsigned i = 0; i < 4; i++) {
		p->b[p->n][0] = (uint8_t)(0x40u + i);
		memcpy(p->b[p->n++] + 1, t + 5 * i, 5);
	}
}

static void plan_bytes(plan_t *p, uint8_t type, const uint8_t *b, unsigned n)
{
	for (unsigned at = 0; at < n; at += 5) {
		unsigned k = n - at < 5 ? n - at : 5;

		memset(p->b[p->n], 0x66, 6);
		p->b[p->n][0] = (uint8_t)(type | k);
		memcpy(p->b[p->n++] + 1, b + at, k);
	}
}

// Frame k of a transmission (k = 0 the first after the header) with the plan's slow data, block after block
static void make_frame(uint8_t f[DSTAR_FRAME_BYTES], const plan_t *p, unsigned k)
{
	uint8_t voice[DSTAR_VOICE_BYTES], slow[DSTAR_SLOW_BYTES];
	unsigned seq = k % DSTAR_FRAMES, blk = (k / DSTAR_FRAMES) * 10u + (seq ? (seq - 1u) / 2u : 0u);

	memset(voice, (int)(k & 0xFFu), sizeof voice);
	memset(slow, 0x66, sizeof slow);
	if (seq && p->n)
		memcpy(slow, p->b[blk % p->n] + (seq & 1u ? 0 : 3), 3);
	dstar_frame_encode(f, voice, slow, seq);
}

static bool feed(dstar_stream_t *s, const plan_t *p, unsigned from, unsigned to, double ber)
{
	uint8_t f[DSTAR_FRAME_BYTES];
	bool ok = true;

	for (unsigned k = from; k < to; k++) {
		make_frame(f, p, k);
		for (unsigned b = 0; b < DSTAR_FRAME_BYTES * 8; b++)
			if ((double)rng() / 4294967296.0 < ber)
				flip(f, b);
		// The framer says sync where it found the pattern (it takes a few errors)
		ok &= dstar_stream_frame(s, f, k % DSTAR_FRAMES == 0);
	}
	return ok;
}

static void end_frame(dstar_stream_t *s, unsigned errs)
{
	uint8_t f[DSTAR_FRAME_BYTES];

	memset(f, 0x5A, sizeof f);
	memcpy(f, dstar_end_pattern, 6);
	for (unsigned e = 0; e < errs; e++)
		flip(f, e * 7);
	dstar_stream_frame(s, f, false);
}

static void test_stream(void)
{
	dstar_stream_t s;
	dstar_header_t h = header("N0CALL", "CQCQCQ", true), d = h;
	uint8_t raw[DSTAR_HDR_FCS_BYTES];
	plan_t p = { .n = 0 };
	char gps[80];
	int n;

	// From the header: the message, a D-PRS line, the end
	n = snprintf(gps, sizeof gps, "$$CRC0000,N0CALL>API51,DSTAR*:!4221.31N/08305.06W>Test\r");
	plan_message(&p, "Hello from the lab");
	plan_bytes(&p, 0x30, (const uint8_t *)gps, (unsigned)n);
	memset(&ev, 0, sizeof ev);
	dstar_stream_init(&s, &OPS, NULL);
	CHECK(dstar_stream_header(&s, &h) && ev.starts == 1 && !memcmp(&ev.start_h, &h, sizeof h), "a call starts");
	CHECK(feed(&s, &p, 0, 63, 0), "three superframes");
	CHECK(ev.voices == 63 && ev.last_voice == 62, "every voice frame: %d", ev.voices);
	CHECK(ev.messages >= 1 && !strcmp(ev.msg, "Hello from the lab"), "the message: %d '%s'", ev.messages, ev.msg);
	CHECK(ev.lines >= 1 && !strcmp(ev.line, gps), "the D-PRS line: %d '%s'", ev.lines, ev.line);
	CHECK(ev.headers == 0 && ev.late_starts == 0, "no late header for a call with one");
	end_frame(&s, 4);
	CHECK(ev.ends == 0 && ev.voices == 64, "four errors in the end pattern: a voice frame");
	end_frame(&s, 3);
	CHECK(ev.ends == 1 && !s.in_call, "three: the end");
	CHECK(!feed(&s, &p, 1, 20, 0) && ev.voices == 64, "frames without a sync start nothing");

	d.flags[0] |= DSTAR_FLAG_DATA;
	CHECK(!dstar_stream_header(&s, &d) && ev.starts == 1, "a data header starts no voice call");

	// Late: joined at frame 30, the header repeated in the slow data after the message, starting anywhere
	for (unsigned skew = 0; skew < 9; skew++) {
		plan_t q = { .n = 0 };

		plan_message(&q, "CQ");
		dstar_header_pack(&h, raw);
		// a few header bytes ahead of a whole copy: the reader must find where it starts
		plan_bytes(&q, 0x50, raw + DSTAR_HDR_FCS_BYTES - skew % 4, skew % 4);
		plan_bytes(&q, 0x50, raw, sizeof raw);
		memset(&ev, 0, sizeof ev);
		dstar_stream_init(&s, &OPS, NULL);
		feed(&s, &q, 30 + skew, 42, 0);
		CHECK(ev.late_starts == 0 && ev.voices == 0, "skew %u: nothing before a sync", skew);
		feed(&s, &q, 42, 42 + 4 * DSTAR_FRAMES, 0);
		CHECK(ev.late_starts == 1 && ev.voices == 4 * DSTAR_FRAMES, "skew %u: joined at the sync", skew);
		CHECK(ev.headers == 1 && !memcmp(&ev.late_h, &h, sizeof h), "skew %u: the header from the slow data (%d)",
		      skew, ev.headers);
		CHECK(!strcmp(ev.msg, "CQ"), "skew %u: the message '%s'", skew, ev.msg);
	}

	// Late, through 0.2 % bit errors: the FCS throws out the copies hit (a copy spans 18 frames), a clean one comes
	// through
	{
		plan_t q = { .n = 0 };

		dstar_header_pack(&h, raw);
		plan_bytes(&q, 0x50, raw, sizeof raw);
		memset(&ev, 0, sizeof ev);
		dstar_stream_init(&s, &OPS, NULL);
		feed(&s, &q, 5, 5 + 20 * DSTAR_FRAMES, 0.002);
		CHECK(ev.headers == 1 && !memcmp(&ev.late_h, &h, sizeof h), "late at 0.2 %%: %d headers", ev.headers);
		CHECK(ev.late_starts >= 1, "late at 0.2 %%: joined");
	}

	// A sync where the count does not expect one: the framer realigned; what was half gathered is dropped
	{
		uint8_t f[DSTAR_FRAME_BYTES];

		memset(&ev, 0, sizeof ev);
		dstar_stream_init(&s, &OPS, NULL);
		dstar_stream_header(&s, &h);
		feed(&s, &p, 0, 8, 0);
		make_frame(f, &p, 21);
		CHECK(dstar_stream_frame(&s, f, true) && s.seq == 1 && !s.first_ok, "realigned on a sync");
		dstar_stream_reset(&s);
		CHECK(ev.ends == 1, "reset ends the call");
		dstar_stream_reset(&s);
		CHECK(ev.ends == 1, "once");
	}
}

static void test_position(void)
{
	char line[96];
	int32_t lat = 7, lon = 7;
	int n;
	uint16_t crc;

	CHECK(dstar_source_valid("N0CALL") && dstar_source_valid("KF8S") && !dstar_source_valid("CQCQCQ") &&
	      !dstar_source_valid("AB"), "MY callsigns a position can belong to");
	n = snprintf(line, sizeof line, "$$CRC0000,N0CALL-9>API51,DSTAR*:!4221.31N/08305.06W>Test\r");
	crc = dstar_fcs((const uint8_t *)line + 10, (size_t)n - 10);
	snprintf(line + 5, 5, "%04X", crc);
	line[9] = ',';
	CHECK(dstar_position_parse((const uint8_t *)line, (size_t)n, "N0CALL", &lat, &lon) == DSTAR_POS_FIX &&
	      lat == 423551666 && lon == -830843333, "GPS-A: %d %d", lat, lon);
	lat = lon = 7;
	CHECK(dstar_position_parse((const uint8_t *)line, (size_t)n, "KF8S", &lat, &lon) == DSTAR_POS_NONE && lat == 7,
	      "GPS-A of another station");
	line[20] ^= 1;
	CHECK(dstar_position_parse((const uint8_t *)line, (size_t)n, "N0CALL", &lat, &lon) == DSTAR_POS_NONE,
	      "GPS-A with a bad CRC");
	n = snprintf(line, sizeof line, "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W*6A\r\n");
	CHECK(dstar_position_parse((const uint8_t *)line, (size_t)n, "N0CALL", &lat, &lon) == DSTAR_POS_FIX &&
	      lat == 481173000 && lon == 115166666, "NMEA RMC: %d %d", lat, lon);
	n = snprintf(line, sizeof line, "$GPRMC,123519,V,,,,,,,230394,,*33\r\n");
	CHECK(dstar_position_parse((const uint8_t *)line, (size_t)n, "N0CALL", &lat, &lon) == DSTAR_POS_NO_FIX,
	      "NMEA without a fix");
}

int main(void)
{
	test_fcs();
	test_header();
	test_frame();
	test_voice();
	test_stream();
	test_position();
	printf("dstarTest: %d checks, %d failures\n", checks, failures);
	return failures ? 1 : 0;
}
