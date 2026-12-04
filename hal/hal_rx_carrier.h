// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#ifndef HAL_RX_CARRIER_H
#define HAL_RX_CARRIER_H

#include <stdint.h>

typedef enum {
	RX_CARRIER_PHASE_EXTREMA,	// raw discriminator extrema in phase counts
	RX_CARRIER_SYNC_LEVELS_Q4,	// means of the negative and positive outer sync symbols, counts x 16
} rx_carrier_source_t;

typedef struct {
	rx_carrier_source_t source;
	int16_t low, high;
	uint32_t age_us;
} rx_carrier_sample_t;

#endif
