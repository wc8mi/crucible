// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// UTM (core/position/utm.c) against PROJ: every point here was projected with pyproj into its EPSG:326zz or 327zz
// zone, the zone picked by the Norway and Svalbard rules. Within 1 m each way, and the same zone
#include <stdio.h>
#include <stdlib.h>
#include "position/utm.h"

static int checks, failures;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); } } while (0)

static const struct { int32_t lat, lon; uint8_t zone; uint32_t east, north; } proj[] = {
	{ 423601000, -710589000, 19, 330448, 4691812 },	// 42.3601, -71.0589
	{ 0, 30000000, 31, 500000, 0 },	// 0.0, 3.0
	{ 1000, -1799999000, 1, 166033, 11 },	// 0.0001, -179.9999
	{ -338688000, 1512093000, 56, 334369, 6250948 },	// -33.8688, 151.2093
	{ 514779000, -15000, 30, 708213, 5707236 },	// 51.4779, -0.0015
	{ -800000000, 5000000, 31, 451550, 1117373 },	// -80.0, 0.5
	{ 839999000, 1799000000, 60, 533830, 9328934 },	// 83.9999, 179.9
	{ 599139000, 107522000, 32, 597980, 6643119 },	// 59.9139, 10.7522
	{ 600000000, 45000000, 32, 249130, 6659950 },	// 60.0, 4.5
	{ 565000000, 30000000, 32, 130903, 6277870 },	// 56.5, 3.0
	{ 639900000, 119900000, 32, 646259, 7099331 },	// 63.99, 11.99
	{ 782232000, 156267000, 33, 514279, 8683355 },	// 78.2232, 15.6267
	{ 720000000, 89999000, 31, 706633, 7999233 },	// 72.0, 8.9999
	{ 720000000, 90000000, 33, 293364, 7999234 },	// 72.0, 9.0
	{ 790000000, 209999000, 33, 627588, 8776538 },	// 79.0, 20.9999
	{ 790000000, 210000000, 35, 372410, 8776538 },	// 79.0, 21.0
	{ 805000000, 329000000, 35, 608530, 8942911 },	// 80.5, 32.9
	{ 805000000, 330000000, 37, 389636, 8943099 },	// 80.5, 33.0
	{ 810000000, 419900000, 37, 552196, 8994550 },	// 81.0, 41.99
	{ -1000, -1000, 30, 833967, 9999989 },	// -0.0001, -0.0001
	{ 356762000, 1396503000, 54, 377856, 3948874 },	// 35.6762, 139.6503
	{ -548019000, -683030000, 19, 544805, 3927030 },	// -54.8019, -68.303
	{ 194326000, -991332000, 14, 486017, 2148700 },	// 19.4326, -99.1332
	{ 641466000, -219426000, 27, 454138, 7113690 },	// 64.1466, -21.9426
	{ -412865000, 1747762000, 60, 313781, 5427053 },	// -41.2865, 174.7762
	{ 450000000, -29000000, 30, 507882, 4982955 },	// 45.0, -2.9
	{ 450000000, -30001000, 30, 499992, 4982950 },	// 45.0, -3.0001
	{ 100000000, -1770000000, 1, 500000, 1105412 },	// 10.0, -177.0
	{ -799900000, -1799900000, 1, 442004, 1118040 },	// -79.99, -179.99
	{ 840000000, 0, 31, 465005, 9329005 },	// 84.0, 0.0
	{ 405000000, -735000000, 18, 627103, 4484335 },	// 40.5, -73.5
	{ 10000000, 1800000000, 60, 833928, 110683 },	// 1.0, 180.0
};

static void test_proj(void)
{
	int worst = 0;
	for (size_t i = 0; i < sizeof proj / sizeof proj[0]; i++) {
		utm_t u;
		bool ok = utm_from_e7(proj[i].lat, proj[i].lon, &u);
		int de = abs((int)u.east - (int)proj[i].east), dn = abs((int)u.north - (int)proj[i].north);
		if (!ok || u.zone != proj[i].zone || u.south != (proj[i].lat < 0) || de > 1 || dn > 1)
			printf("FAIL point %zu (%d, %d): zone %u east %u north %u, PROJ %u %u %u\n", i, (int)proj[i].lat,
				(int)proj[i].lon, u.zone, (unsigned)u.east, (unsigned)u.north, proj[i].zone,
				(unsigned)proj[i].east, (unsigned)proj[i].north);
		CHECK(ok && u.zone == proj[i].zone && de <= 1 && dn <= 1);
		worst = de > worst ? de : dn > worst ? dn : worst;
	}
	printf("# worst difference from PROJ: %d m\n", worst);
}

// UTM stops at 80 S and 84 N, and needs a longitude
static void test_range(void)
{
	utm_t u;
	CHECK(!utm_from_e7(-800000001, 0, &u));
	CHECK(!utm_from_e7(840000001, 0, &u));
	CHECK(!utm_from_e7(0, 1800000001, &u));
	CHECK(!utm_from_e7(0, -1800000001, &u));
	CHECK(utm_from_e7(-800000000, -1800000000, &u) && u.zone == 1 && u.south);
}

int main(void)
{
	test_proj();
	test_range();
	printf("# utmTest %s (%d checks, %d failures)\n", failures ? "FAILED" : "PASSED", checks, failures);
	return failures != 0;
}
