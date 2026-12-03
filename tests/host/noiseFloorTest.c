// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The noise floor per band (core/radio/noise_floor.h): the first sample seeds it, it settles at the low percentile of
// noisy readings (not the minimum, not the mean), a burst moves it little, the bands keep their own, and a reset
// forgets them.
#include <stdio.h>
#include <stdlib.h>
#include "radio/noise_floor.h"

static unsigned checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { printf("FAIL line %d: %s\n", __LINE__, #c); failures++; } } while (0)

static uint32_t now;

// n polls of band b reading lo..hi dBm, evenly (a fixed sequence, so the result doesn't depend on a random seed)
static void feed(noise_floor_t *f, uint8_t b, int lo, int hi, unsigned n)
{
	unsigned span = (unsigned)(hi - lo + 1);
	for (unsigned i = 0; i < n; i++) {
		now += 25;
		noise_floor_learn(f, b, (int16_t)(lo + (int)((i * 7u) % span)), now);
	}
}

int main(void)
{
	noise_floor_t f;
	noise_floor_reset(&f);
	CHECK(noise_floor_dbm(&f, 0) == NOISE_FLOOR_NONE && noise_floor_dbm(&f, 1) == NOISE_FLOOR_NONE);
	CHECK(noise_floor_band(299999999u) == 0 && noise_floor_band(300000000u) == 1 && noise_floor_band(146520000u) == 0);
	CHECK(noise_floor_band(446000000u) == 1);

	// The first sample seeds it
	noise_floor_learn(&f, 1, -97, now);
	CHECK(noise_floor_dbm(&f, 1) == -97 && f.n[1] == 1 && f.last_ms[1] == now);
	CHECK(noise_floor_dbm(&f, 0) == NOISE_FLOOR_NONE);

	// Readings spread evenly over -104..-95 (10 values): it settles near the 20th percentile (-103 / -102), over the
	// minimum and well under the mean (-99.5)
	feed(&f, 1, -104, -95, 4000);
	int16_t q = noise_floor_dbm(&f, 1);
	CHECK(q >= -103 && q <= -101);

	// A neighbor's 1 s burst 30 dB over it moves it 2 dB at most, and it comes back
	feed(&f, 1, -70, -70, 40);
	CHECK(noise_floor_dbm(&f, 1) <= q + 2);
	feed(&f, 1, -104, -95, 400);
	CHECK(noise_floor_dbm(&f, 1) <= q + 1 && noise_floor_dbm(&f, 1) >= q - 1);

	// A floor that comes down (the radio carried away from a noise source): follows within seconds
	feed(&f, 1, -115, -115, 200);	// 5 s
	CHECK(noise_floor_dbm(&f, 1) == -115);
	// ... and one that goes up (a noisy site): about 1.25 dB a second, within 20 s for 20 dB
	feed(&f, 1, -95, -95, 800);
	CHECK(noise_floor_dbm(&f, 1) == -95);

	// VHF keeps its own (Dave's site: S8 on VHF, S5 on UHF)
	feed(&f, 0, -80, -78, 400);
	CHECK(noise_floor_dbm(&f, 0) >= -80 && noise_floor_dbm(&f, 0) <= -79 && noise_floor_dbm(&f, 1) == -95);

	// Readings past the stored range clamp, not wrap
	noise_floor_t g;
	noise_floor_reset(&g);
	noise_floor_learn(&g, 0, -300, 0);
	CHECK(noise_floor_dbm(&g, 0) == -(NOISE_FLOOR_BIAS - 1));
	noise_floor_learn(&g, 1, 300, 0);
	CHECK(noise_floor_dbm(&g, 1) == NOISE_FLOOR_BIAS - 1);
	noise_floor_learn(&g, 2, -100, 0);	// no third band
	CHECK(noise_floor_dbm(&g, 2) == NOISE_FLOOR_NONE);

	// Power on forgets them
	noise_floor_reset(&f);
	CHECK(noise_floor_dbm(&f, 0) == NOISE_FLOOR_NONE && noise_floor_dbm(&f, 1) == NOISE_FLOOR_NONE && f.n[0] == 0);

	printf("# noiseFloorTest: %u checks, %s\n", checks, failures ? "FAILED" : "PASSED");
	return failures ? EXIT_FAILURE : EXIT_SUCCESS;
}
