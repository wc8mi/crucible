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
	// PHASE_EXTREMA: the magnitude at which the source saturates, so an extreme within a few counts of +-limit is
	// where the input stopped, not the signal's peak (0: the 14-bit full scale). Unused for SYNC_LEVELS_Q4
	int16_t limit;
} rx_carrier_sample_t;

// A band's calibration of the samples (board_t.rx_carrier_cal, [0] UHF and [1] VHF; core/radio/freq_check.h): the
// station's carrier minus where the radio listens, in Hz, is (midpoint_q4 - zero_q4) / 16 x mhz_per_count / 1000.
// The midpoint is (low + high) / 2 in counts x 16. mhz_per_count is signed (a high-side mixer turns the slope over);
// 0 = not calibrated, and the screen shows the raw midpoint. With hal_radio_t.rx_measure, all of it holds for the
// measuring set-up
typedef struct rx_carrier_cal {
	int32_t mhz_per_count;	// milli-Hz of carrier offset per count of midpoint
	int32_t zero_q4;	// the midpoint of a carrier on frequency, counts x 16
	// A DMR burst's typical span (high - low), counts x 16: with one extreme at the limit, the other one less half
	// this gives a coarse midpoint (freq_check_result_t.coarse_hz). It varies with the station's deviation, so the
	// coarse reading is good to some 150 Hz. 0 = none
	int32_t span_q4;
} rx_carrier_cal_t;

#endif
