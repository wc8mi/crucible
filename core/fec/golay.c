// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke

#include "golay.h"
#include "golay_fix.h"

uint32_t fec_golay24_encode(uint16_t data12)
{
	data12 &= 0xFFF;
	return ((uint32_t)data12 << 12) | golay_parity12(data12);
}

int fec_golay24_decode(uint32_t cw, uint16_t *data12)
{
	uint32_t fixed;
	int n = golay24_fix(cw & 0xFFFFFF, &fixed);

	if (n >= 0) {
		*data12 = (uint16_t)(fixed >> 12);
	}
	return n;
}

uint32_t fec_golay23_encode(uint16_t data12)
{
	return fec_golay24_encode(data12) >> 1;
}

// The 23-bit word through the extended decoder (golay23_fix, golay_fix.h)
int fec_golay23_decode(uint32_t cw, uint16_t *data12)
{
	uint32_t fixed;
	int n = golay23_fix(cw, &fixed);

	if (n < 0) {
		return 0;	// unreachable for a perfect code; keeps the contract total
	}
	*data12 = (uint16_t)(fixed >> 11);
	return n;
}

uint32_t fec_golay18_encode(uint8_t data6)
{
	return fec_golay24_encode(data6 & 0x3F);
}

// The 6 deleted data bits are known zeros, so an error pattern touching them is rejected.
int fec_golay18_decode(uint32_t cw, uint8_t *data6)
{
	uint32_t fixed;
	int n = golay24_fix(cw & 0x3FFFF, &fixed);

	if (n < 0 || (fixed >> 18)) {
		return -1;
	}
	*data6 = (uint8_t)((fixed >> 12) & 0x3F);
	return n;
}
