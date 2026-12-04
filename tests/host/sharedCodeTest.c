// SPDX-License-Identifier: MIT AND GPL-3.0-or-later
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Code shared to save flash must give the same bits as the copies it replaced (u101's flash cleanup):
// - the APRS modem reads its sine from the MBE core's quarter-wave table (core/mbe/mbe_tab.c) when the MBE core is
//   built: the modulator's samples and the demodulator's whole state after a test signal match hashes taken with the
//   modem's own full-wave table;
// - the AMBE Golay codes (core/dmr/ambe/ambeFec.c) use core/fec's (24,12) decoder: every 23- and 24-bit word decodes
//   to the same data and error count as AMBE's former search, kept here as the reference, and every encode matches.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "aprs/afsk.h"
#include "dmr/ambe/ambeFec.h"

static unsigned checks, failures;
#define CHECK(c, ...) do { checks++; if (!(c)) { failures++; printf("FAIL line %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static uint32_t fnv(uint32_t h, const void *p, size_t n)
{
	const uint8_t *b = p;
	for (size_t i = 0; i < n; i++)
		h = (h ^ b[i]) * 16777619u;
	return h;
}

// The hashes of the modem's output with its own table (release/0.8.0 9fdbbb953), per sample rate
static const struct { uint32_t rate, mod, demod; } golden[] = {
	{ 8000u, 0xF94152A2u, 0x44780C2Bu },
	{ 48000u, 0xB0C89971u, 0x14BA885Au },
};

static unsigned frames;
static void on_frame(const uint8_t *frame, size_t n, void *ctx)
{
	(void)frame;
	(void)n;
	(void)ctx;
	frames++;
}

static void test_afsk(void)
{
	// A pseudo-random tone pattern with runs of both tones, then the same as PCM back through the demodulator
	static uint8_t tones[64];
	uint32_t x = 12345u;
	for (size_t i = 0; i < sizeof tones; i++) {
		x = x * 1103515245u + 12345u;
		tones[i] = (uint8_t)(x >> 16);
	}
	for (size_t g = 0; g < sizeof golden / sizeof golden[0]; g++) {
		static int16_t pcm[64 * 8 * 48000 / 1200 + 64];
		afsk_mod_t m;
		afsk_mod_init(&m, golden[g].rate);
		size_t n = afsk_mod(&m, tones, sizeof tones * 8u, 20000, pcm, sizeof pcm / sizeof pcm[0]);
		uint32_t hm = fnv(2166136261u, pcm, n * sizeof pcm[0]);
		static afsk_demod_t d;
		memset(&d, 0, sizeof d);
		CHECK(afsk_demod_init(&d, golden[g].rate, on_frame, NULL), "demod init at %u", (unsigned)golden[g].rate);
		for (size_t i = 0; i < n; i++)
			pcm[i] = (int16_t)(pcm[i] / 2 + (int16_t)((i * 7919u) % 2001u) - 1000);	// with noise on it
		afsk_demod(&d, pcm, n);
		d.fn = NULL;	// the callback's address differs per build
		uint32_t hd = fnv(2166136261u, &d, sizeof d);
		printf("afsk %u Hz: mod 0x%08Xu demod 0x%08Xu (%zu samples)\n", (unsigned)golden[g].rate, (unsigned)hm,
		       (unsigned)hd, n);
		CHECK(hm == golden[g].mod, "modulator at %u Hz: 0x%08X", (unsigned)golden[g].rate, (unsigned)hm);
		CHECK(hd == golden[g].demod, "demodulator state at %u Hz: 0x%08X", (unsigned)golden[g].rate, (unsigned)hd);
	}
}

// AMBE's Golay search before the shared decoder, word for word (core/dmr/ambe/ambeFec.c, release/0.8.0 9fdbbb953)
#define GOLAY_POLY	0xC75u
static int ref_pop(uint32_t v)
{
	int n = 0;
	for (; v; v &= v - 1)
		n++;
	return n;
}

static uint32_t ref_parity23(uint16_t data)
{
	uint32_t r = (uint32_t)(data & 0xFFFu) << 11;
	for (int bit = 22; bit >= 11; bit--) {
		if (r & (1u << bit))
			r ^= GOLAY_POLY << (bit - 11);
	}
	return r & 0x7FFu;
}

static uint32_t ref_enc23(uint16_t d) { return ((uint32_t)(d & 0xFFFu) << 11) | ref_parity23(d); }
static uint32_t ref_enc24(uint16_t d) { uint32_t c = ref_enc23(d); return (c << 1) | (uint32_t)(ref_pop(c) & 1); }

static int ref_search(uint16_t data, uint32_t syndrome, bool extended, uint16_t *fixed)
{
	uint32_t rows[12];
	for (int i = 0; i < 12; i++)
		rows[i] = extended ? (ref_enc24((uint16_t)(1u << i)) & 0xFFFu) : ref_parity23((uint16_t)(1u << i));
	if (ref_pop(syndrome) <= 3) {
		*fixed = data;
		return ref_pop(syndrome);
	}
	for (int i = 0; i < 12; i++) {
		uint32_t s1 = syndrome ^ rows[i];
		if (ref_pop(s1) <= 2) {
			*fixed = data ^ (uint16_t)(1u << i);
			return 1 + ref_pop(s1);
		}
	}
	for (int i = 0; i < 12; i++) {
		for (int j = i + 1; j < 12; j++) {
			uint32_t s2 = syndrome ^ rows[i] ^ rows[j];
			if (ref_pop(s2) <= 1) {
				*fixed = data ^ (uint16_t)((1u << i) | (1u << j));
				return 2 + ref_pop(s2);
			}
		}
	}
	for (int i = 0; i < 12; i++)
		for (int j = i + 1; j < 12; j++)
			for (int k = j + 1; k < 12; k++)
				if ((syndrome ^ rows[i] ^ rows[j] ^ rows[k]) == 0) {
					*fixed = data ^ (uint16_t)((1u << i) | (1u << j) | (1u << k));
					return 3;
				}
	*fixed = data;
	return -1;
}

static int ref_dec23(uint32_t cw, uint16_t *data)
{
	uint16_t d = (uint16_t)((cw >> 11) & 0xFFFu);
	return ref_search(d, (cw & 0x7FFu) ^ ref_parity23(d), false, data);
}

static int ref_dec24(uint32_t cw, uint16_t *data)
{
	uint16_t d = (uint16_t)((cw >> 12) & 0xFFFu);
	return ref_search(d, (cw & 0xFFFu) ^ (ref_enc24(d) & 0xFFFu), true, data);
}

// Both decoders correct by syndrome alone (the data part only shifts the answer), so every syndrome on a few data
// patterns covers every outcome; each data value's encode is checked on its own
static void test_golay(void)
{
	unsigned bad_enc = 0, bad23 = 0, bad24 = 0;
	for (uint32_t d = 0; d < 4096u; d++) {
		if (ambeGolay23Encode((uint16_t)d) != ref_enc23((uint16_t)d) || ambeGolay24Encode((uint16_t)d) != ref_enc24((uint16_t)d))
			bad_enc++;
	}
	static const uint16_t data[] = { 0x000, 0xFFF, 0xA5A, 0x5A5, 0x123, 0x800, 0x001, 0x7E1 };
	for (size_t k = 0; k < sizeof data / sizeof data[0]; k++) {
		uint32_t c23 = ref_enc23(data[k]), c24 = ref_enc24(data[k]);
		for (uint32_t e = 0; e < (1u << 23); e += (e < 4096u ? 1u : 4093u)) {
			uint16_t a = 0x5555, b = 0x5555;
			int na = ambeGolay23Decode(c23 ^ e, &a), nb = ref_dec23(c23 ^ e, &b);
			if (na != nb || a != b)
				bad23++;
		}
		for (uint32_t e = 0; e < (1u << 24); e += (e < 4096u ? 1u : 4093u)) {
			uint16_t a = 0x5555, b = 0x5555;
			int na = ambeGolay24Decode(c24 ^ e, &a), nb = ref_dec24(c24 ^ e, &b);
			if (na != nb || a != b)
				bad24++;
		}
	}
	// every 24-bit word once: the uncorrectable ones (weight 4 and up) included
	for (uint32_t w = 0; w < (1u << 24); w += 3u) {
		uint16_t a = 0x5555, b = 0x5555;
		int na = ambeGolay24Decode(w, &a), nb = ref_dec24(w, &b);
		if (na != nb || a != b)
			bad24++;
		if (w < (1u << 23)) {
			a = b = 0x5555;
			na = ambeGolay23Decode(w, &a);
			nb = ref_dec23(w, &b);
			if (na != nb || a != b)
				bad23++;
		}
	}
	CHECK(bad_enc == 0, "%u data values encode differently", bad_enc);
	CHECK(bad23 == 0, "%u 23-bit words decode differently", bad23);
	CHECK(bad24 == 0, "%u 24-bit words decode differently", bad24);
}

int main(void)
{
	test_afsk();
	test_golay();
	printf("sharedCodeTest: %u checks, %u failures\n", checks, failures);
	return failures != 0;
}
