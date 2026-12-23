// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The arguments of the debug link's VFO frequency request (docs/spec/debuglink.md 3.8, op 5). Pure code, so the
// host tests check what the radio takes.
#ifndef DL_VFO_H
#define DL_VFO_H

#include <stdbool.h>
#include <stdint.h>
#include "debuglink/dl_dmrip.h"
#include "radio/radio.h"

// a: n bytes after the operation: the RX frequency, then the TX frequency if given (simplex without it). False when the
// length is neither or the radio core would refuse the pair: a detour then ends here instead of keying on the
// frequency the VFO had
static inline bool dl_vfo_set_args(const uint8_t *a, uint16_t n, uint32_t *rx_hz, uint32_t *tx_hz)
{
	if (n != 4u && n != 8u) {
		return false;
	}
	*rx_hz = dl_get32(a);
	*tx_hz = n == 8u ? dl_get32(a + 4) : *rx_hz;
	return radio_vfo_pair_ok(*rx_hz, *tx_hz);
}

#endif
