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

// A highlight change the radio core's queue had no room for is still to be sent. The keys are not reported as handled
// until it is, so no PTT press is judged on the highlight before it
bool ui_lh_pending(void);

// Once per pass: sends what is pending, follows highlights the radio core ended, and ends the highlight when no view
// shows it. True: something changed on the display
bool ui_lh_tick(const radio_view_t *v);

// Up, Down and the knob on a view that shows the list. True: used
bool ui_lh_key(const input_event_t *ev);

// The list between y and bottom, newest first, scrolled to the highlight. Two lines an entry where four lines of text
// fit, else one. all false: only whole entries that fit from the newest, no scroll bar
void ui_lh_draw_rows(int y, int bottom, bool all);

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
