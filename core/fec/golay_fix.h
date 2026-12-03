// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The (24,12,8) Golay code's encoder and 4-step decoder (golay.h), as static inline functions: golay.c and the AMBE
// frame FEC (dmr/ambe/ambeFec.c) both include it, so they don't link whether the other is built, and with LTO the
// two copies fold into one (identical code folding).
#ifndef FEC_GOLAY_FIX_H
#define FEC_GOLAY_FIX_H

#include <stdint.h>

// Parity rows P[j] of the (24,12,8) systematic generator [I | B] (TIA-102.BAAA-A Table 5-3,
// 4-digit octal parity halves). Row j belongs to data bit 11-j. Its low bit is the overall
// parity bit; the upper 11 bits are x^(22-j) mod g(x), g = x^11+x^10+x^6+x^5+x^4+x^2+1 (6165 octal).
static const uint16_t golay_row[12] = {
	06165, 03073, 07550, 03664, 01732, 06631, 03315, 01547, 06706, 05227, 04476, 04353,
};

static inline unsigned golay_popcnt(uint32_t v)
{
	unsigned n = 0;
	for (; v; v &= v - 1) {
		n++;
	}
	return n;
}

// d * B over GF(2): XOR of the parity rows of the set data bits.
static inline uint16_t golay_parity12(uint16_t d)
{
	uint16_t p = 0;
	for (unsigned j = 0; j < 12; j++) {
		if (d & (0x800 >> j)) {
			p ^= golay_row[j];
		}
	}
	return p;
}

// s * B^T: B is orthogonal (B B^T = I), which turns the syndrome of a parity-side error
// pattern into the error pattern itself. Bit j is the dot product of s with row j.
static inline uint16_t golay_parity12_t(uint16_t s)
{
	uint16_t p = 0;
	for (unsigned j = 0; j < 12; j++) {
		p |= (uint16_t)(golay_popcnt(s & golay_row[j]) & 1) << (11 - j);
	}
	return p;
}

// Column i of B as a 12-bit vector (row i of B^T).
static inline uint16_t golay_column(unsigned i)
{
	uint16_t c = 0;
	for (unsigned j = 0; j < 12; j++) {
		c |= (uint16_t)((golay_row[j] >> (11 - i)) & 1) << (11 - j);
	}
	return c;
}

// Error-pattern search for the extended code (the classic 4-step decoder for G = [I | B],
// B B^T = I). With r = (a | b) and e = (e1 | e2): s = b + aB = e2 + e1 B, s' = s B^T = e1 + e2 B^T.
// On success *fixed is the corrected word and the return value is the weight corrected.
static inline int golay24_fix(uint32_t cw, uint32_t *fixed)
{
	uint16_t a = (cw >> 12) & 0xFFF;
	uint16_t b = cw & 0xFFF;
	uint16_t s = b ^ golay_parity12(a);
	uint16_t e1 = 0;
	uint16_t e2 = 0;
	int ok = 0;

	if (golay_popcnt(s) <= 3) {
		e2 = s;
		ok = 1;
	}
	for (unsigned i = 0; i < 12 && !ok; i++) {
		if (golay_popcnt(s ^ golay_row[i]) <= 2) {
			e1 = 0x800 >> i;
			e2 = s ^ golay_row[i];
			ok = 1;
		}
	}
	if (!ok) {
		uint16_t s2 = golay_parity12_t(s);
		if (golay_popcnt(s2) <= 3) {
			e1 = s2;
			ok = 1;
		}
		for (unsigned i = 0; i < 12 && !ok; i++) {
			uint16_t c = golay_column(i);
			if (golay_popcnt(s2 ^ c) <= 2) {
				e2 = 0x800 >> i;
				e1 = s2 ^ c;
				ok = 1;
			}
		}
	}
	if (!ok) {
		return -1;
	}
	*fixed = cw ^ ((uint32_t)e1 << 12) ^ e2;
	return (int)(golay_popcnt(e1) + golay_popcnt(e2));
}

// The (23,12,7) word r (bits 22..0) corrected through the extended decoder. Its overall parity bit is rebuilt as even
// parity; if r had an odd number of errors the rebuilt bit is wrong and a 3-error word looks like 4 errors, so the
// other value is tried. The code is perfect: one of the two always lands within 3 of a code word. Returns the errors
// corrected and *fixed23 the corrected word, or -1 (unreachable)
static inline int golay23_fix(uint32_t r, uint32_t *fixed23)
{
	uint32_t fixed;
	uint32_t p;

	r &= 0x7FFFFF;
	p = golay_popcnt(r) & 1;
	if (golay24_fix((r << 1) | p, &fixed) < 0 && golay24_fix((r << 1) | (p ^ 1), &fixed) < 0) {
		return -1;
	}
	*fixed23 = fixed >> 1;
	return (int)golay_popcnt(*fixed23 ^ r);
}

#endif
