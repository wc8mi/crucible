// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The receiver's noise floor per band (docs/spec/radio-features.md 3.5): what the signal strength reads on an empty
// channel, learned from idle polls whose noise reading says no carrier. One floor for VHF (under
// NOISE_FLOOR_VHF_TOP_HZ) and one for the rest, because local noise and the receiver's own floor differ by band.
//
// Each floor is a running low percentile, not an average or a minimum: an average climbs with a carrier too weak to
// open the squelch (it passes the learn gate), and a minimum sits on the lowest outlier, a few dB under what the
// receiver hears. A sample under the floor moves it down NOISE_FLOOR_DOWN, one over it moves it up NOISE_FLOOR_UP
// (1/32 dB each), so it settles where a fifth of the samples read lower (DOWN / (DOWN + UP) = 0.8 over it). At the
// 25 ms poll it drifts up at most 1.25 dB/s, so a burst of a second moves it about 1 dB, and down 5 dB/s. The first
// sample seeds it. RAM only: it starts again at power on.
//
// Threading: the radio task's. No hardware access, so the host tests run it as it is.
#ifndef RADIO_NOISE_FLOOR_H
#define RADIO_NOISE_FLOOR_H

#include <stdbool.h>
#include <stdint.h>

#define NOISE_FLOOR_BANDS	2		// 0 VHF, 1 UHF (and up)
#define NOISE_FLOOR_VHF_TOP_HZ	300000000u	// as ref_trim.h's REF_TRIM_VHF_TOP_HZ: every band lies on one side
#define NOISE_FLOOR_FRAC	32		// steps a dB
#define NOISE_FLOOR_DOWN	4		// steps down for a sample under the floor ...
#define NOISE_FLOOR_UP		1		// ... and up for one over it: the 20th percentile
#define NOISE_FLOOR_NONE	INT16_MAX	// no floor known
#define NOISE_FLOOR_BIAS	256		// the stored floor is (dBm + BIAS) steps, so it stays positive

typedef struct {
	uint16_t q[NOISE_FLOOR_BANDS];		// the floor, (dBm + NOISE_FLOOR_BIAS) * NOISE_FLOOR_FRAC
	uint32_t n[NOISE_FLOOR_BANDS];		// samples since power on, 0 = none (no floor)
	uint32_t last_ms[NOISE_FLOOR_BANDS];	// the last sample's time
} noise_floor_t;

static inline uint8_t noise_floor_band(uint32_t rx_hz)
{
	return rx_hz < NOISE_FLOOR_VHF_TOP_HZ ? 0u : 1u;
}

static inline void noise_floor_reset(noise_floor_t *f)
{
	for (unsigned b = 0; b < NOISE_FLOOR_BANDS; b++) {
		f->q[b] = 0;
		f->n[b] = 0;
		f->last_ms[b] = 0;
	}
}

// One idle reading of band b
static inline void noise_floor_learn(noise_floor_t *f, uint8_t b, int16_t rssi_dbm, uint32_t now_ms)
{
	if (b >= NOISE_FLOOR_BANDS) {
		return;
	}
	int32_t dbm = rssi_dbm < -(NOISE_FLOOR_BIAS - 1) ? -(NOISE_FLOOR_BIAS - 1) :
		      rssi_dbm > NOISE_FLOOR_BIAS - 1 ? NOISE_FLOOR_BIAS - 1 : rssi_dbm;
	uint16_t x = (uint16_t)((dbm + NOISE_FLOOR_BIAS) * NOISE_FLOOR_FRAC);
	uint16_t q = f->q[b];
	if (f->n[b] == 0) {
		q = x;
	} else if (x < q) {
		q = (uint16_t)(q - x < NOISE_FLOOR_DOWN ? x : q - NOISE_FLOOR_DOWN);
	} else if (x > q) {
		q = (uint16_t)(x - q < NOISE_FLOOR_UP ? x : q + NOISE_FLOOR_UP);
	}
	f->q[b] = q;
	if (f->n[b] != UINT32_MAX) {
		f->n[b]++;
	}
	f->last_ms[b] = now_ms;
}

// Band b's floor in dBm, rounded to the nearest; NOISE_FLOOR_NONE before its first sample
static inline int16_t noise_floor_dbm(const noise_floor_t *f, uint8_t b)
{
	if (b >= NOISE_FLOOR_BANDS || f->n[b] == 0) {
		return NOISE_FLOOR_NONE;
	}
	return (int16_t)((f->q[b] + NOISE_FLOOR_FRAC / 2) / NOISE_FLOOR_FRAC - NOISE_FLOOR_BIAS);
}

#endif
