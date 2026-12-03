// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// UTM (utm.h): Snyder, USGS Professional Paper 1395, equations 3-21, 8-9 and 8-10, on WGS 84, as lyra XE1POC's fork
// projects it. The meridian distance's large term, up to 9,300 km, is a 64-bit integer from the latitude in 1e-7
// degree; every other term is under a few hundred km, so single-precision float on the FPU keeps it within a few cm

#include "config.h"
#if CONFIG_GPS_UTM
#include "utm.h"

#define DEG_E7		10000000
#define RAD_E7		1.7453292519943295e-9f	// radians per 1e-7 degree
#define K0_Q39		6107154838LL		// 0.9996 a A0 per 1e-7 degree of latitude, times 2^39 (meters)
#define NORTH_SOUTH_Q39	((int64_t)10000000 << 39)
#define K		0.9996f
#define A		6378137.0f
#define E2		0.0066943799901413165f
#define EP2		0.006739496742276434f
#define KA2		16032.092929822331f	// 0.9996 a A2, A4 and A6 (meters)
#define KA4		16.825467847777546f
#define KA6		0.02179204590613675f

// sin and cos for |x| <= pi/2, Taylor to x^15: within float rounding there
static void sincos_half(float x, float *s, float *c)
{
	float x2 = x * x;
	*s = x * (1.0f - x2 / 6.0f * (1.0f - x2 / 20.0f * (1.0f - x2 / 42.0f * (1.0f - x2 / 72.0f *
		(1.0f - x2 / 110.0f * (1.0f - x2 / 156.0f * (1.0f - x2 / 210.0f)))))));
	*c = 1.0f - x2 / 2.0f * (1.0f - x2 / 12.0f * (1.0f - x2 / 30.0f * (1.0f - x2 / 56.0f *
		(1.0f - x2 / 90.0f * (1.0f - x2 / 132.0f * (1.0f - x2 / 182.0f * (1.0f - x2 / 240.0f)))))));
}

static unsigned utm_zone(int32_t lat_e7, int32_t lon_e7)
{
	if (lon_e7 == 180 * DEG_E7)
		return 60u;
	unsigned zone = (unsigned)(((int64_t)lon_e7 + 180 * DEG_E7) / (6 * DEG_E7)) + 1u;
	if (lat_e7 >= 56 * DEG_E7 && lat_e7 < 64 * DEG_E7 && lon_e7 >= 3 * DEG_E7 && lon_e7 < 12 * DEG_E7)
		return 32u;
	if (lat_e7 >= 72 * DEG_E7 && lon_e7 >= 0 && lon_e7 < 42 * DEG_E7)
		return lon_e7 < 9 * DEG_E7 ? 31u : lon_e7 < 21 * DEG_E7 ? 33u : lon_e7 < 33 * DEG_E7 ? 35u : 37u;
	return zone;
}

// Rounds to the nearest whole number; x is well inside int32_t
static int32_t round_f(float x)
{
	return (int32_t)(x >= 0.0f ? x + 0.5f : x - 0.5f);
}

bool utm_from_e7(int32_t lat_e7, int32_t lon_e7, utm_t *out)
{
	if (lat_e7 < -80 * DEG_E7 || lat_e7 > 84 * DEG_E7 || lon_e7 < -180 * DEG_E7 || lon_e7 > 180 * DEG_E7)
		return false;
	unsigned zone = utm_zone(lat_e7, lon_e7);
	float s, c;
	sincos_half((float)lat_e7 * RAD_E7, &s, &c);
	float dlambda = (float)(lon_e7 - ((int32_t)zone * 6 - 183) * DEG_E7) * RAD_E7;
	float s2 = s * s, c2 = c * c;
	float t = s2 / c2, ecc = EP2 * c2;
	// the prime vertical radius a / sqrt(1 - e2 sin2): e2 sin2 is under 0.0067, so this series is exact to 1e-12 and
	// no square root (or errno and the C library's state behind sqrtf) is linked
	float x = E2 * s2;
	float v = A * (1.0f + x * (0.5f + x * (0.375f + x * (0.3125f + x * 0.2734375f))));
	float d = dlambda * c, d2 = d * d, d4 = d2 * d2;
	// sin 2phi, sin 4phi and sin 6phi from the one sine and cosine
	float s2p = 2.0f * s * c, s4p = 2.0f * s2p * (c2 - s2), s6p = s2p * (3.0f - 4.0f * s2p * s2p);
	float east = K * v * d * (1.0f + (1.0f - t + ecc) * d2 / 6.0f +
		(5.0f - 18.0f * t + t * t + 72.0f * ecc - 58.0f * EP2) * d4 / 120.0f);
	float north = -KA2 * s2p + KA4 * s4p - KA6 * s6p + K * v * (s / c) * d2 * (0.5f +
		(5.0f - t + 9.0f * ecc + 4.0f * ecc * ecc) * d2 / 24.0f +
		(61.0f - 58.0f * t + t * t + 600.0f * ecc - 330.0f * EP2) * d4 / 720.0f);
	// the integer term in meters times 2^39, made positive in the south by the false northing; then 2^-10 meter
	int64_t n_q39 = (int64_t)lat_e7 * K0_Q39 + (lat_e7 < 0 ? NORTH_SOUTH_Q39 : 0);
	int64_t n_q10 = (n_q39 >> 29) + (int64_t)round_f(north * 1024.0f);
	out->zone = (uint8_t)zone;
	out->south = lat_e7 < 0;
	out->east = (uint32_t)(500000 + round_f(east));
	out->north = n_q10 > 0 ? (uint32_t)((n_q10 + 512) >> 10) : 0u;
	return true;
}
#endif
