// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The Last heard list on the display (CONFIG_LAST_HEARD, docs/spec/radio-features.md): one page and one row drawer
// for every view that shows the radio core's list
#ifndef UI_LAST_HEARD_H
#define UI_LAST_HEARD_H
#include <stdbool.h>
#include <stdint.h>
#include "config.h"
#if CONFIG_LAST_HEARD
#include "ui_nav.h"
#include "ui_screens.h"
#include "radio/last_heard.h"

extern const ui_scr_def_t ui_last_heard_screen;
extern const ui_scr_def_t ui_last_heard_menu_screen;

unsigned ui_lh_count(void);

// The entry with this serial (0: the newest). False: not in the list
bool ui_lh_entry(uint32_t serial, last_heard_t *out);

// The entry highlighted on the view in front: its serial, 0 none
uint32_t ui_lh_selected(void);

// OK (RADIO_LH_GO), Reply privately or Talk here on an entry (radio_req_last_heard_tune), sent again until the radio
// core has it
void ui_lh_tune(uint32_t serial, uint8_t kind);

// view.lh_target_rev of the PTT line in the frame drawn last, 0: it has none, or not with the entry above it. A new
// frame starts with 0, so a screen that draws neither can't have PTT answer the entry
extern uint16_t ui_lh_shown;

// Before and after each frame: tells the radio core how many keys are handled (input_keys_taken) and whom the screen
// shows, once both hold. A PTT press waits for the first and is refused without the second. dirty: a frame is still
// to be drawn. dark: the backlight is off
void ui_lh_report(uint16_t taken, bool dirty, bool dark);

// Once per pass: sends what is pending, follows highlights the radio core ended, and ends the highlight when no view
// shows it. True: something changed on the display
bool ui_lh_tick(const radio_view_t *v);

// Up, Down and the knob on a view that shows the list. True: used
bool ui_lh_key(const input_event_t *ev);

// The list between y and bottom, newest first, scrolled to the highlight. Two lines an entry where four lines of text
// fit, else one. all false: only whole entries that fit from the newest, no scroll bar. False: no room for any
bool ui_lh_draw_rows(int y, int bottom, bool all);

// The rest of a screen of the list from y down: banner, rows, and the bottom line: whom PTT calls or why it calls no one
// while an entry is highlighted, else hint
void ui_lh_draw_list(const radio_view_t *v, int y, const char *hint);

// "TG 91 TS2 CC1": whom a target calls and with which codes. Returns the text, in out
const char *ui_lh_target(const radio_override_t *o, char *out, size_t cap);

// "N0CALL": who an entry heard, for one line of text
void ui_lh_who(const last_heard_t *e, char *out, size_t cap);

// "TG 9" or the mode's name
void ui_lh_group(const last_heard_t *e, char *out, size_t cap);

// Why PTT is refused on the entry highlighted, or was refused (RADIO_PTTR_*). NULL: it is not
const char *ui_lh_why_text(uint8_t why);

#if CONFIG_QUICK_WATCH
// ui_quickwatch.c: what Quick Watch does with an entry
void ui_quickwatch_left(void);		// the radio core left it to tune an entry
int ui_quickwatch_free(void);		// the lowest free slot, -1 none
void ui_quickwatch_talk(const last_heard_t *e);
void ui_quickwatch_pin(const last_heard_t *e);
#endif
#endif
#endif
