// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The UI's Position screen over core/position (ui_svc.h): the board GPS, whatever else is built. Without CONFIG_GPS
// the weak stand-ins answer "no GPS" (ui_svc_stub.c)
// The UTC clock's shims (CONFIG_CLOCK) are at the end: the clock needs no GPS
#include "config.h"
#if CONFIG_GPS
#include "ui_svc.h"
#include "position/position.h"
#include "board.h"
#include "hal_time.h"

// The Position screen reads the board GPS from the position service, the one place its NMEA goes
bool ui_svc_position(ui_position_t *out)
{
	position_gps_t g;
	if (!board_has_gps() || !position_gps(&g, hal_millis())) {
		return false;
	}
	out->fix = g.fix;
	out->sats = g.sats;
	out->lat_e7 = g.lat;
	out->lon_e7 = g.lon;
	out->alt_ok = g.alt_m != POSITION_ALT_NONE;
	out->alt_m = out->alt_ok ? (int16_t)g.alt_m : 0;
	out->mode = g.mode;
	out->in_view = g.in_view;
	out->hdop10 = g.hdop10;
	out->speed_kmh = g.speed_kmh;
	out->course = g.course;
	out->utc_hms = g.utc_hms;
	return true;
}

#if CONFIG_GPS && CONFIG_POSITION && CONFIG_SATELLITE_TLE
bool ui_svc_position_save_gps(void)
{
	return board_has_gps() && position_save_gps(hal_millis());
}
#endif
// The status strip's GPS icon: what the position service was last told, so a change from the debug link counts too
uint8_t ui_svc_gps_power(void)
{
	return !board_has_gps() ? UI_GPS_POWER_NONE : position_gps_enabled() ? UI_GPS_POWER_ON : UI_GPS_POWER_OFF;
}

#if CONFIG_GPS_SKY
bool ui_svc_gps_sat(uint8_t i, ui_gps_sat_t *out)
{
	sky_sat_t k;
	bool used;
	if (!position_gps_sat(i, &k, &used)) {
		return false;
	}
	out->sys = (uint8_t)k.sys;	// SKY_* and UI_GNSS_* share their order
	out->num = (uint8_t)k.num;
	out->elev = k.elev == SKY_ELEV_NONE ? 0xFFu : (uint8_t)k.elev;
	out->snr = (uint8_t)k.snr;
	out->az = k.az2 == SKY_AZ_NONE ? 0xFFFFu : (uint16_t)(k.az2 * 2u);
	out->used = used;
	return true;
}
#endif
#endif

#if CONFIG_CLOCK
// The UTC clock (ui_svc.h) for the Date & time screen and the pass list: core/clock takes its own lock
#include <stddef.h>
#include "ui_svc.h"
#include "clock/clock.h"
#include "hal_time.h"

bool ui_svc_clock_now(int64_t *utc_s, uint8_t *src, uint32_t *age_s)
{
	uint32_t now = hal_millis();
	if (!clock_now(utc_s, src, now))
		return false;
	if (age_s != NULL)
		*age_s = clock_age_s(now);
	return true;
}

bool ui_svc_clock_set(int64_t utc_s)
{
	return clock_set(utc_s, CLOCK_SRC_MANUAL, hal_millis());
}
#endif
