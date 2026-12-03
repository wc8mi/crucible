// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// UTM coordinates (WGS 84) from a position in 1e-7 degree, as in position.h: zone, easting and northing in whole
// meters, within a meter of PROJ inside 80 S to 84 N. The zone rules and the series follow lyra XE1POC's fork
// (CREDITS.md); the arithmetic is single-precision float and 64-bit integers, so no double math library is linked
#ifndef UTM_H
#define UTM_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint8_t zone;		// 1-60, with the Norway and Svalbard exceptions
	bool south;		// the southern hemisphere: northing counts from 10,000 km at the equator
	uint32_t east, north;	// meters
} utm_t;

// False outside 80 S to 84 N or a longitude outside +-180 degrees, where UTM is not defined
bool utm_from_e7(int32_t lat_e7, int32_t lon_e7, utm_t *out);

#endif
