// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The user interface task (docs/ux/, docs/spec/ui.md)
#ifndef UI_H
#define UI_H

#include "config.h"
#include "ui_app.h"

void ui_start(void);
// The boot splash without the boot text, drawn as soon as the display is up (the start-up task, before the storage and
// the radio's set-up): the UI task draws it again with the boot text once it starts
void ui_boot_splash(void);
// The screen shown now, for the debug link's view: "home", "quick", "hub", "find", "diag", "hotspot", ... (any task)
const char *ui_screen_name(void);
#if CONFIG_PA_LEVEL_MENU
// The power calibration menu (ui_pacal.c), for the debug link's view
typedef struct {
	const char *screen, *level;	// "" off the screen, and off its adjust page
	uint8_t slot, test;		// 1..3, 0 none; 1 while a test is keyed
	int16_t steps;			// the adjusted level's steps from the reference
} ui_pacal_status_t;
void ui_pacal_status(ui_pacal_status_t *s);
// Before each ui_app_tick: the screen is dark, or the key that lit it is still down, so OK tests nothing
void ui_pacal_dark(bool dark);
// OK is the test key now: the UI task reads its level often enough to follow it
bool ui_pacal_key_watch(void);
#endif
// What is on screen (screen, depth, focus, banner, lock, Find query), as of the UI task's last pass (any task)
void ui_get_status(ui_app_status_t *st);
// The backlight level last set, percent (any task)
uint8_t ui_backlight(void);
// The level on the panel, which trails ui_backlight() while a ramp runs (hal_display_t backlight_ramp_ms), and whether one runs
uint8_t ui_backlight_level(void);
bool ui_backlight_ramping(void);
// The debug link's brightness over the stored one, 10-100 %, RAM only; 0 ends it (any task). Dim and off times still
// apply. Lets a test hold a level whose PWM it measures
void ui_brightness_override(uint8_t pct);

#endif
