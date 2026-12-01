// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The backlight ramp (backlight_ramp.h): linear in percent over the ramp's time. The board maps each percent to its
// hardware (hal_display_t set_backlight, or set_backlight_step while the ramp runs).
#include "backlight_ramp.h"

void bl_ramp_start(bl_ramp_t *r, uint8_t now_level, uint8_t to, uint32_t now, uint16_t ms)
{
	uint8_t from = r->active ? r->level : now_level;
	r->from = from;
	r->to = to;
	r->level = from;
	r->start = now;
	r->ms = ms;
	r->active = ms != 0 && from != to;
	if (!r->active)
		r->level = to;
}

uint8_t bl_ramp_level(bl_ramp_t *r, uint32_t now)
{
	if (!r->active)
		return r->level;
	uint32_t t = now - r->start;
	if (t >= r->ms) {
		r->active = false;
		r->level = r->to;
		return r->level;
	}
	int32_t span = (int32_t)r->to - (int32_t)r->from;
	r->level = (uint8_t)((int32_t)r->from + span * (int32_t)t / (int32_t)r->ms);
	return r->level;
}
