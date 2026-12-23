// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit power calibration on the radio: Settings > Advanced > Power calibration
// (docs/spec/ui.md 2.8). One screen with pages, so leaving it always ends the radio's
// hold. The user never types a power number: Up / Down move a level by whole steps, the physical PTT tests it on the
// slot's frequency, and Save writes the slot, the same presets the Codeplug page reads (debuglink.md 3.31).
// core/radio keys the test (radio.h radio_pa_menu_t) and keeps the bounds; this is the pages and the numbers
#include "config.h"

#if CONFIG_PA_LEVEL_MENU
#include <string.h>
#include "board.h"
#include "fmt.h"
#include "gfx.h"
#include "radio/pa_presets.h"
#include "ui.h"
#include "ui_nav.h"

enum { P_INTRO, P_SLOTS, P_EMPTY, P_FREQ, P_CHECK, P_LEVELS, P_ADJUST, P_SAVE, P_DISCARD, P_CLEAR };
enum { OP_NONE, OP_SAVE, OP_CLEAR, OP_UNDO };
#define FREQ_DIGITS	8	// MHz with three digits and five decimals: 446.00000
#define BUSY_MS		1500u	// the radio didn't take the menu in this time: it is busy
#define LOST_MS		500u	// a finished write whose result has not come by now lost it

static struct {
	uint8_t page, slot, level, op;
	uint16_t focus, top, first;
	settings_pa_profile_t slots[SETTINGS_PA_PROFILES];	// as stored
	settings_pa_profile_t work;				// the slot as adjusted here
	settings_pa_profile_t kept;				// ... as it was opened, without values the radio ignores
	settings_pa_profile_t sent;				// what a pending Save or Clear writes
	uint32_t busy_ms;					// when the pending write was last seen running
	uint32_t hz;		// the open slot's frequency
	uint32_t typed;		// the frequency's digits so far
	uint8_t digits;
	bool open, typing, seen, keyed, tested, home_after, undo_after, rearm;
	uint32_t open_ms, key_ms, draw_ms;
	tr_id_t why;		// why a step didn't move, followed by the other level's name when why_level >= 0
	int8_t why_level;
	char toast[72];		// ui_toast keeps the pointer
} pc;

// ---- values ----

static uint16_t unit(void)
{
	uint16_t u = ui_svc_pacal_unit();
	return u != 0u ? u : 1u;
}

// The drive in force without the slot: what "factory" (or the tuning table) gives
static uint16_t reference(uint8_t l)
{
	uint16_t ref = 0, min = 0, max = 0;
	(void)radio_pa_drive_bounds(pc.hz, l, &ref, &min, &max);	// ref is set even where nothing can be adjusted
	return ref;
}

static bool listed(uint8_t l)
{
	return l < board.power_count && l < SETTINGS_PA_LEVELS && radio_pa_drive_alias(pc.hz, l) == l && reference(l) != 0u;
}

static uint8_t level_count(void)
{
	uint8_t n = 0;
	for (uint8_t l = 0; l < board.power_count; l++)
		n += listed(l);
	return n;
}

static uint8_t level_at(uint16_t row)
{
	for (uint8_t l = 0; l < board.power_count; l++) {
		if (listed(l) && row-- == 0u)
			return l;
	}
	return 0;
}

static uint16_t effective(const settings_pa_profile_t *p, uint8_t l)
{
	return p->drive[l] != 0u ? p->drive[l] : reference(l);
}

static const settings_pa_profile_t *stored(void)
{
	return &pc.slots[pc.slot];
}

// The stored value of this frequency's level: 0 when the slot holds nothing (or was just cleared)
static uint16_t stored_drive(uint8_t l)
{
	return stored()->hz == pc.hz ? stored()->drive[l] : 0u;
}

static unsigned changes(void)
{
	unsigned n = 0;
	for (uint8_t l = 0; l < SETTINGS_PA_LEVELS; l++)
		n += pc.work.drive[l] != pc.kept.drive[l];
	return n;
}

static bool all_reference(const settings_pa_profile_t *p)
{
	for (uint8_t l = 0; l < SETTINGS_PA_LEVELS; l++) {
		if (p->drive[l] != 0u)
			return false;
	}
	return true;
}

// A stored value the bounds no longer allow is ignored by the radio; it is shown and saved as the reference
static void sanitize(settings_pa_profile_t *p)
{
	for (uint8_t l = 0; l < SETTINGS_PA_LEVELS; l++) {
		uint16_t ref = 0, min = 0, max = 0;
		if (p->drive[l] != 0u && (!radio_pa_drive_bounds(p->hz, l, &ref, &min, &max) || p->drive[l] < min ||
		    p->drive[l] > max || radio_pa_drive_alias(p->hz, l) != l))
			p->drive[l] = 0;
	}
	for (uint8_t l = 0; l < SETTINGS_PA_LEVELS && !pa_presets_valid(p->hz, p->drive); l++)
		p->drive[l] = 0;
}

// ---- text ----

static void sb_mhz5(sbuf_t *b, uint32_t hz)
{
	sb_u32(b, hz / 1000000u, 1);
	sb_chr(b, '.');
	sb_u32(b, hz % 1000000u / 10u, 5);
}

// "440.00000-449.99999 MHz": the 10 MHz block a slot's levels serve
static void sb_block(sbuf_t *b, uint32_t hz)
{
	uint32_t lo = settings_pa_block(hz);
	sb_mhz5(b, lo);
	sb_chr(b, '-');
	sb_mhz5(b, lo + SETTINGS_PA_BLOCK_HZ - 10u);
	sb_str(b, " MHz");
}

// The other slots in this slot's 10 MHz block, which an older firmware's exact-frequency slots can leave: each of
// them then serves its own frequency only, until one is left (settings.c pa_match). *other: the last one found
static uint8_t block_others(uint8_t *other)
{
	uint8_t n = 0;
	for (uint8_t i = 0; i < SETTINGS_PA_PROFILES; i++) {
		if (i != pc.slot && pc.slots[i].hz != 0u && pc.hz != 0u &&
		    settings_pa_block(pc.slots[i].hz) == settings_pa_block(pc.hz)) {
			*other = i;
			n++;
		}
	}
	return n;
}

static bool shares_block(void)
{
	uint8_t other;
	return block_others(&other) != 0u;
}

// What serves this slot's frequencies once it is cleared (settings.c pa_match): the radio's own levels in the block,
// the one slot left in it for the whole block, or with two or more left, the radio's own on this frequency only
static void sb_cleared(sbuf_t *b)
{
	uint8_t other = 0, left = block_others(&other);
	if (left == 0u) {
		sb_str(b, TR(PACAL_BODY_CLEAR_BLOCK, "The radio goes back to its own levels in this 10 MHz block:"));
	} else if (left == 1u) {
		sb_str(b, TR(PACAL_BODY_CLEAR_OTHER, "The other slot then applies to this 10 MHz block:"));
		sb_str(b, "\n");
		sb_str(b, TR(PACAL_TITLE_SLOT, "Slot "));
		sb_u32(b, other + 1u, 1);
		sb_str(b, ": ");
		sb_mhz5(b, pc.slots[other].hz);
		sb_str(b, " MHz");
	} else {
		sb_str(b, TR(PACAL_BODY_CLEAR, "The radio goes back to its own levels on this frequency."));
		return;
	}
	sb_str(b, "\n");
	sb_block(b, pc.hz);
}

static int32_t rounded(int32_t v, int32_t u)
{
	return (v < 0 ? v - u / 2 : v + u / 2) / u;
}

// The steps from the reference. Where the levels are the user's choice the values are whole units, so it is the
// difference of the two numbers shown
static int32_t steps_from(uint8_t l, uint16_t drive)
{
	int32_t u = unit();
	if (radio_pa_drive_free(pc.hz, NULL))
		return rounded(drive, u) - rounded(reference(l), u);
	return rounded((int32_t)drive - reference(l), u);
}

// "+3 (68)": the steps from the reference, then the stored value in the board's units. Both are rounded: a factory
// drive is seldom a whole number of units
static void sb_steps(sbuf_t *b, uint8_t l, uint16_t drive)
{
	int32_t u = unit(), n = steps_from(l, drive);
	if (n > 0)
		sb_chr(b, '+');
	sb_i32(b, n);
	sb_str(b, " (");
	sb_i32(b, rounded(drive, u));
	sb_chr(b, ')');
}

static bool from_table(uint8_t l)
{
	return ui_svc_pacal_table(pc.hz, l);
}

static const char *level_name(uint8_t l)
{
	return board_power_name(l, pc.hz);
}

static const char *slot_title(char *buf, size_t len, const char *lead, const char *tail)
{
	sbuf_t b;
	sb_init(&b, buf, len);
	sb_str(&b, lead);
	sb_u32(&b, pc.slot + 1u, 1);
	sb_str(&b, tail);
	return buf;
}

static void toast_slot(const char *tail)
{
	(void)slot_title(pc.toast, sizeof pc.toast, TR(PACAL_TITLE_SLOT, "Slot "), tail);
	ui_toast(pc.toast);
}

static void toast_deny(uint8_t why)
{
	static char buf[48];
	ui_toast(ui_deny_text(ui_view(), why, buf, sizeof buf));
}

// ---- moving between the pages ----

static void go(uint8_t page)
{
	pc.page = page;
	pc.focus = 0;
	pc.top = 0;
	pc.first = 0;
	ui_dirty();
}

static void reload(void)
{
	if (!ui_svc_pacal_slots(pc.slots))
		memset(pc.slots, 0, sizeof pc.slots);
}

static void to_slots(void)
{
	radio_req_pa_menu_hold(0);
	go(P_SLOTS);
	pc.focus = pc.slot;
}

static void to_levels(uint16_t focus)
{
	go(P_LEVELS);
	pc.focus = focus;
}

// The slot's values to work from, at pc.hz
static void load_work(void)
{
	pc.kept = (settings_pa_profile_t){ .hz = pc.hz };
	if (stored()->hz == pc.hz)
		pc.kept = *stored();
	sanitize(&pc.kept);
	pc.work = pc.kept;
}

static void open_slot(void)
{
	pc.hz = stored()->hz;
	load_work();
	radio_req_pa_menu_hold(pc.hz);
	to_levels(0);
}

static void freq_page(void)
{
	pc.typed = ui_view()->ch.tx_hz / 10u;
	pc.digits = FREQ_DIGITS;
	pc.typing = false;
	go(P_FREQ);
}

static uint32_t typed_hz(void)
{
	uint32_t v = pc.typed;
	for (uint8_t i = pc.digits; i < FREQ_DIGITS; i++)
		v *= 10u;	// 446 is 446.00000
	return v * 10u;
}

static void toast_block(uint8_t slot)
{
	sbuf_t b;
	sb_init(&b, pc.toast, sizeof pc.toast);
	sb_str(&b, TR(PACAL_TOAST_BLOCK_IN_SLOT, "This 10 MHz block is in slot "));
	sb_u32(&b, slot + 1u, 1);
	ui_toast(pc.toast);
}

// A 10 MHz block belongs to one slot: says which, when another one has it
static bool in_another_slot(uint32_t hz)
{
	for (uint8_t i = 0; i < SETTINGS_PA_PROFILES; i++) {
		if (i != pc.slot && hz != 0u && pc.slots[i].hz != 0u &&
		    settings_pa_block(pc.slots[i].hz) == settings_pa_block(hz)) {
			toast_block(i);
			return true;
		}
	}
	return false;
}

// Undo would bring back a frequency whose block another slot holds now: says which (the store refuses it too)
static bool undo_blocked(void)
{
	uint8_t i = ui_svc_pacal_undo_blocked(pc.slot);
	if (i >= SETTINGS_PA_PROFILES)
		return false;
	toast_block(i);
	return true;
}

static void freq_done(void)
{
	uint32_t hz = typed_hz();
	if (in_another_slot(hz))
		return;
	if (hz == 0u || !board_in_band(hz, true)) {
		ui_toast(TR(PACAL_TOAST_BAND, "The radio can't transmit there"));
		return;
	}
	pc.hz = hz;
	radio_req_pa_menu_hold(hz);	// the radio's transmit checks answer in the view (ui_pacal_tick)
	go(P_CHECK);
}

static void why(tr_id_t text, int level)
{
	pc.why = text;
	pc.why_level = (int8_t)level;
}

static void arm(void)
{
	radio_req_pa_menu_level(pc.level, effective(&pc.work, pc.level));
}

static void disarm(void)
{
	radio_req_pa_menu_level(pc.level, 0);
}

static void adjust(uint8_t l)
{
	if (ui_view()->pa_menu_hz == pc.hz && ui_view()->pa_menu_deny != TXDENY_NONE) {
		toast_deny(ui_view()->pa_menu_deny);
		return;
	}
	pc.level = l;
	pc.tested = false;
	why(TR_NONE, -1);
	go(P_ADJUST);
	arm();
}

// The nearest level under (or over) the one being adjusted that has its own place
static bool neighbor(int dir, uint8_t *out)
{
	for (int i = (int)pc.level + dir; i >= 0 && i < board.power_count; i += dir) {
		if (listed((uint8_t)i)) {
			*out = (uint8_t)i;
			return true;
		}
	}
	return false;
}

static void step(int n)
{
	uint16_t ref, lo, hi;
	uint8_t l = pc.level, other = 0;
	ui_dirty();
	if (!pa_presets_range(pc.hz, l, pc.work.drive, &ref, &lo, &hi)) {
		why(TRN(PACAL_WHY_FIXED, "This level can't be adjusted"), -1);
		return;
	}
	uint16_t cur = pc.work.drive[l];
	settings_pa_profile_t next = pc.work;
	bool free = radio_pa_drive_free(pc.hz, NULL);
	next.drive[l] = free ? pa_presets_step_grid(ref, unit(), lo, hi, cur, n) :
			pa_presets_step(ref, unit(), lo, hi, cur, n);
	if (next.drive[l] != cur && pa_presets_valid(pc.hz, next.drive)) {
		pc.work = next;
		why(TR_NONE, -1);
		arm();
		return;
	}
	if (free) {	// nothing but the range's ends stops a step
		why(n < 0 ? TRN(PACAL_WHY_BOTTOM, "Lowest for this level") : TRN(PACAL_WHY_TOP, "Highest for this level"), -1);
		return;
	}
	bool beside = neighbor(n < 0 ? -1 : 1, &other);
	if (pa_presets_step(ref, unit(), lo, hi, cur, -n) == cur)
		why(TRN(PACAL_WHY_FIXED, "This level can't be adjusted"), -1);
	else if (n < 0 && !beside)
		why(TRN(PACAL_WHY_BOTTOM, "Lowest for this level"), -1);
	else if (n < 0 && lo > effective(&pc.work, other))
		why(TRN(PACAL_WHY_FLOOR, "Lowest the radio allows"), -1);
	else if (n < 0)
		why(TRN(PACAL_WHY_BELOW, "Can't go below "), other);
	else if (!beside)
		why(TRN(PACAL_WHY_TOP, "Highest for this level"), -1);
	else
		why(TRN(PACAL_WHY_ABOVE, "Can't go above "), other);
}

// A write on its way to the flash: the keys wait for its end (ui_pacal_stored), which changes the page
static void pending(uint8_t op, bool posted)
{
	if (posted) {
		pc.op = op;
		pc.busy_ms = ui_st.now_ms;
	} else {
		ui_toast(TR(PACAL_TOAST_BUSY, "Not now: the radio is busy"));
	}
}

static void save(void)
{
	settings_pa_profile_t next = pc.work;
	next.hz = pc.hz;
	static const settings_pa_profile_t none = { 0 };
	pc.sent = next;
	pending(OP_SAVE, ui_svc_pacal_store(pc.slot, &next, stored()->hz != 0u ? stored() : &none));
}

static void clear(void)
{
	settings_pa_profile_t next = { .hz = stored()->hz };
	pc.sent = next;
	pending(OP_CLEAR, ui_svc_pacal_store(pc.slot, &next, stored()));
}

static void undo(void)
{
	pending(OP_UNDO, ui_svc_pacal_undo(pc.slot));
}

// The storage job's end (UI_EV_PA_STORED)
void ui_pacal_stored(bool ok)
{
	uint8_t op = pc.op;
	pc.op = OP_NONE;
	if (ui_frame()->scr != SCR_PACAL || op == OP_NONE)
		return;
	disarm();	// the pages it opens have nothing to test
	reload();
	if (!ok) {
		ui_toast(TR(PACAL_TOAST_NOT_SAVED, "Couldn't save: try again"));
		if (op == OP_UNDO)
			ui_dirty();
		return;
	}
	if (op == OP_UNDO) {
		toast_slot(TR(PACAL_TOAST_UNDONE, ": undone"));
		if (stored()->hz == 0u)
			to_slots();
		else
			open_slot();
		return;
	}
	load_work();
	toast_slot(op == OP_CLEAR || stored()->hz == 0u ? TR(PACAL_TOAST_CLEARED, " cleared. Undo is in this list.") :
		   TR(PACAL_TOAST_SAVED, " saved. Undo is in this list."));
	to_levels(0);
}

// Whether the pending write shows in the slot: an Undo is used up, and a Save or Clear left what it sent (a slot with
// every level at the reference is stored empty)
static bool write_done(void)
{
	if (pc.op == OP_UNDO)
		return !ui_svc_pacal_undo_ready(pc.slot);
	reload();
	static const settings_pa_profile_t none = { 0 };
	return memcmp(stored(), all_reference(&pc.sent) ? &none : &pc.sent, sizeof none) == 0;
}

// The result is a UI event, which a full queue drops, and the keys wait for it: the slot itself answers instead
static void check_pending(uint32_t now_ms)
{
	if (pc.op == OP_NONE)
		return;
	if (ui_svc_pacal_busy())
		pc.busy_ms = now_ms;
	else if (now_ms - pc.busy_ms >= LOST_MS)
		ui_pacal_stored(write_done());
}

// ---- lists ----

static bool can_undo(void)
{
	return ui_svc_pacal_undo_ready(pc.slot);
}

static uint16_t count(void)
{
	switch (pc.page) {
	case P_SLOTS:
		return SETTINGS_PA_PROFILES;
	case P_LEVELS:
		return (uint16_t)(level_count() + 1u + can_undo() + (stored()->hz != 0u));
	case P_EMPTY:
	case P_DISCARD:
	case P_CLEAR:
		return 2;
	default:
		return 0;
	}
}

// The rows after the levels: Save, then Undo and Clear where they apply
enum { ROW_SAVE, ROW_UNDO, ROW_CLEAR };
static uint8_t after_levels(uint16_t extra)
{
	if (extra == 0u)
		return ROW_SAVE;
	return extra == 1u && can_undo() ? ROW_UNDO : ROW_CLEAR;
}

static void item(uint16_t i, ui_item_t *it)
{
	sbuf_t b, v;
	sb_init(&b, it->label, sizeof it->label);
	sb_init(&v, it->value, sizeof it->value);
	switch (pc.page) {
	case P_SLOTS:
		sb_str(&b, TR(PACAL_TITLE_SLOT, "Slot "));
		sb_u32(&b, i + 1u, 1);
		if (pc.slots[i].hz != 0u)
			sb_mhz5(&v, pc.slots[i].hz);
		else
			sb_str(&v, TR(PACAL_VALUE_EMPTY, "Empty"));
		break;
	case P_LEVELS: {
		uint8_t n = level_count();
		if (i < n) {
			uint8_t l = level_at(i);
			sb_str(&b, level_name(l));
			sb_str(&v, pc.work.drive[l] != pc.kept.drive[l] ? TR(PACAL_VALUE_CHANGED, "Changed") :
			       pc.work.drive[l] != 0u ? TR(PACAL_VALUE_SAVED, "Saved") :
			       stored_drive(l) != 0u ? TR(PACAL_VALUE_IGNORED, "Not used") :
			       from_table(l) ? TR(PACAL_VALUE_TABLE, "Table") : TR(PACAL_VALUE_FACTORY, "Factory"));
			break;
		}
		switch (after_levels((uint16_t)(i - n))) {
		case ROW_SAVE: {
			sb_str(&b, TR(PACAL_ROW_SAVE, "Save slot "));
			sb_u32(&b, pc.slot + 1u, 1);
			unsigned c = changes();
			if (c == 0u) {
				sb_str(&v, TR(PACAL_VALUE_NO_CHANGES, "No changes"));
			} else {
				sb_u32(&v, c, 1);
				sb_str(&v, c == 1u ? TR(PACAL_VALUE_CHANGE, " change") : TR(PACAL_VALUE_CHANGES, " changes"));
			}
			break;
		}
		case ROW_UNDO:
			sb_str(&b, TR(PACAL_ROW_UNDO, "Undo last save"));
			break;
		default:
			sb_str(&b, TR(PACAL_ROW_CLEAR, "Clear slot"));
			break;
		}
		break;
	}
	case P_EMPTY:
		sb_str(&b, i == 0u ? TR(PACAL_ROW_NEW, "New frequency") : TR(PACAL_ROW_UNDO, "Undo last save"));
		break;
	case P_DISCARD:
		sb_str(&b, i == 0u ? TR(PACAL_ROW_KEEP_EDITING, "No, keep editing") : TR(PACAL_ROW_DISCARD, "Yes, discard"));
		if (i == 1u)
			it->flags |= UI_ITEM_WARN;
		break;
	case P_CLEAR:
		sb_str(&b, i == 0u ? TR(PACAL_ROW_KEEP_SLOT, "No, keep it") : TR(PACAL_ROW_CLEAR_YES, "Yes, clear it"));
		if (i == 1u)
			it->flags |= UI_ITEM_WARN;
		break;
	default:
		break;
	}
}

static void leave_levels(bool home)
{
	pc.undo_after = false;
	if (changes() != 0u) {
		pc.home_after = home;
		go(P_DISCARD);
	} else if (home) {
		ui_go_home();
	} else {
		to_slots();
	}
}

static void select_row(uint16_t i)
{
	switch (pc.page) {
	case P_SLOTS:
		pc.slot = (uint8_t)i;
		if (stored()->hz != 0u)
			open_slot();
		else if (can_undo())
			go(P_EMPTY);
		else
			freq_page();
		break;
	case P_EMPTY:
		if (i == 0u)
			freq_page();
		else if (!undo_blocked())
			undo();
		break;
	case P_LEVELS: {
		uint8_t n = level_count();
		if (i < n) {
			adjust(level_at(i));
			break;
		}
		switch (after_levels((uint16_t)(i - n))) {
		case ROW_SAVE:
			if (changes() != 0u)
				go(P_SAVE);
			else
				ui_toast(TR(PACAL_TOAST_NOTHING, "No changes to save"));
			break;
		case ROW_UNDO:
			// Undo reloads the slot, so changes not saved are asked about first
			if (undo_blocked())
				break;
			if (changes() != 0u) {
				pc.undo_after = true;
				go(P_DISCARD);
			} else {
				undo();
			}
			break;
		default:
			go(P_CLEAR);
			break;
		}
		break;
	}
	case P_DISCARD:
		if (i == 0u) {
			to_levels(0);
		} else if (pc.undo_after) {
			to_levels(0);
			undo();
		} else if (pc.home_after)
			ui_go_home();
		else
			to_slots();
		break;
	case P_CLEAR:
		to_levels(0);
		if (i == 1u)
			clear();
		break;
	default:
		break;
	}
}

// ---- keys ----

// Back: one page up
static void back(void)
{
	switch (pc.page) {
	case P_INTRO:
		ui_pop();
		break;
	case P_SLOTS:
		ui_pop();
		break;
	case P_EMPTY:
	case P_CHECK:
		to_slots();
		break;
	case P_FREQ:
		if (pc.typing && pc.digits != 0u) {
			pc.typed /= 10u;
			pc.digits--;
			ui_dirty();
		} else {
			to_slots();
		}
		break;
	case P_LEVELS:
		leave_levels(false);
		break;
	case P_ADJUST:
		if (ui_view()->pa_menu == RADIO_PA_MENU_KEYED) {
			disarm();	// ends the test; armed again for the next press once the radio has stopped (menu_tick)
			pc.rearm = true;
		} else {
			disarm();
			to_levels(0);
			for (uint16_t i = 0; i < level_count(); i++) {
				if (level_at(i) == pc.level)
					pc.focus = i;
			}
		}
		break;
	case P_SAVE:
	case P_CLEAR:
	case P_DISCARD:
		to_levels(0);
		break;
	default:
		break;
	}
}

static void key(const input_event_t *ev)
{
	bool press = ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_LONG;
	bool move = press || ev->gesture == GESTURE_REPEAT || ev->action == ACT_ENC_STEP;
	int turn = ev->action == ACT_ENC_STEP ? (ev->value > 8 ? 8 : ev->value < -8 ? -8 : ev->value) : 0;
	int updown = ev->action == ACT_NAV_UP ? 1 : ev->action == ACT_NAV_DOWN ? -1 : turn;

	// A write's end changes the page, so until then nothing may arm a level. Long Back still leaves
	if (pc.op != OP_NONE) {
		if (ev->action == ACT_BACK && ev->gesture == GESTURE_LONG)
			ui_go_home();
		return;
	}
	if (ev->action == ACT_BACK) {
		if (ev->gesture == GESTURE_LONG) {
			// Home from anywhere, asking first where changes would be lost
			bool editing = pc.page == P_LEVELS || pc.page == P_ADJUST || pc.page == P_SAVE || pc.page == P_CLEAR;
			if (pc.page == P_ADJUST)
				disarm();
			if (editing)
				leave_levels(true);
			else if (pc.page != P_DISCARD)
				ui_go_home();
		} else if (ev->gesture == GESTURE_PRESS) {
			back();
		}
		return;
	}
	if (pc.page == P_ADJUST) {
		int ten = ev->action == ACT_NAV_RIGHT ? 10 : ev->action == ACT_NAV_LEFT ? -10 : 0;
		if ((updown != 0 || ten != 0) && move)
			step(updown != 0 ? updown : ten);
		else if (ev->action == ACT_SELECT && press && ui_view()->pa_menu != RADIO_PA_MENU_KEYED)
			back();
		return;
	}
	if (pc.page == P_FREQ) {
		if (ev->action >= ACT_DIGIT_0 && ev->action <= ACT_DIGIT_9 && press) {
			if (!pc.typing) {
				pc.typing = true;
				pc.typed = 0;
				pc.digits = 0;
			}
			if (pc.digits < FREQ_DIGITS) {
				pc.typed = pc.typed * 10u + (uint32_t)(ev->action - ACT_DIGIT_0);
				pc.digits++;
				ui_dirty();
			}
		} else if (ev->action == ACT_SELECT && press) {
			freq_done();
		}
		return;
	}
	if (pc.page == P_INTRO) {
		// Until the radio has taken the menu, its PTT is the channel's: nothing here may look like a test
		if (ev->action == ACT_SELECT && press && pc.seen)
			go(P_SLOTS);
		return;
	}
	if (pc.page == P_SAVE) {
		if (ev->action == ACT_SELECT && press) {
			to_levels(0);
			save();
		} else if (updown != 0 && move) {
			pc.first = updown > 0 ? (uint16_t)(pc.first ? pc.first - 1u : 0u) : (uint16_t)(pc.first + 1u);
			ui_dirty();
		}
		return;
	}
	uint16_t n = count();
	if (n == 0u)
		return;
	// The knob's forward turn moves down the list, as in every list
	int dir = ev->action == ACT_NAV_UP ? -1 : ev->action == ACT_NAV_DOWN ? 1 : turn > 0 ? 1 : turn < 0 ? -1 : 0;
	if (dir != 0 && move) {
		pc.focus = (uint16_t)((pc.focus + n + dir) % n);
		ui_dirty();
	} else if (ev->action == ACT_SELECT && ev->gesture == GESTURE_PRESS) {
		select_row(pc.focus);
	} else if (ev->action >= ACT_DIGIT_1 && ev->action <= ACT_DIGIT_9 && press) {
		uint16_t row = (uint16_t)(ev->action - ACT_DIGIT_1);
		if (row < n && pc.page != P_DISCARD && pc.page != P_CLEAR) {
			pc.focus = row;
			select_row(row);
		}
	}
}

void ui_pacal_key(const input_event_t *ev)
{
	key(ev);
}

// ---- drawing ----

// A titled page of text, with the screen's own hint
static void text_page(const char *title, const char *text, const char *hint)
{
	(void)ui_draw_titled_text_page(ui_view(), &ui_st, title, text, &pc.first);
	ui_draw_bottom(&ui_st, hint);
}

static void list_page(const char *title, const char *body, const char *hint)
{
	const ui_list_t list = {
		.name = title, .body = body, .count = count(), .focus = pc.focus, .top = &pc.top, .item = item, .hint = hint,
	};
	ui_draw_list(ui_view(), &ui_st, &list);
}

static void big_center(const font_t *f, int y, const char *s, color_t c)
{
	gfx_text(f, (gfx_width() - gfx_text_width(f, s)) / 2, y, s, c);
}

static void adjust_draw(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	bool keyed = v->pa_menu == RADIO_PA_MENU_KEYED;
	uint8_t l = pc.level;
	int w = gfx_width();
	char buf[96], title[24];
	sbuf_t b;
	gfx_clear(ui_col.bg);
	(void)slot_title(title, sizeof title, TR(PACAL_TITLE_SLOT, "Slot "), " ");
	int y = ui_draw_top(v, &ui_st, title, level_name(l)) + 1;

	uint16_t drive = effective(&pc.work, l);
	sb_init(&b, buf, sizeof buf);
	sb_steps(&b, l, drive);
	uint16_t warn = 0;
	bool over = radio_pa_drive_free(pc.hz, &warn) && drive > warn;
	big_center(L->large, y, buf, keyed ? ui_col.tx : over ? ui_col.warn : ui_col.fg);
	y += L->large->h + 1;
	// A short display gives the room to the instructions: two lines of them under the bar
	bool tall = y + L->tiny->h + 2 + 11 + 2 * L->tiny->h <= L->hint_y;
	if (tall) {
		// Under the value: where it counts from, or while testing the time of the longest test
		sb_init(&b, buf, sizeof buf);
		if (keyed) {
			uint32_t limit = RADIO_PA_ARM_MS / 1000u;
			if (v->tot_s != 0u && v->tot_s < limit)
				limit = v->tot_s;
			uint32_t used = (ui_st.now_ms - pc.key_ms) / 1000u;
			sb_mmss(&b, used < limit ? used : limit);
			sb_str(&b, TR(PACAL_BODY_OF, " of "));
			sb_mmss(&b, limit);
		} else {
			sb_str(&b, from_table(l) ? TR(PACAL_BODY_FROM_TABLE, "from table (stored)") :
			       TR(PACAL_BODY_FROM_FACTORY, "from factory (stored)"));
		}
		big_center(L->tiny, y, buf, keyed ? ui_col.fg : ui_col.dim);
		y += L->tiny->h + 2;
	}

	// The bar: from the lowest to the highest drive the level may take, a tick at the reference
	uint16_t ref = reference(l), lo = ref, hi = ref;
	if (!pa_presets_range(pc.hz, l, pc.work.drive, &ref, &lo, &hi) || lo > hi)
		lo = hi = ref;
	int32_t from = lo < ref ? lo : ref, to = hi > ref ? hi : ref;
	if (drive < from)
		from = drive;
	if (drive > to)
		to = drive;
	int x0 = 4, span = w - 9;
	int32_t range = to > from ? to - from : 1;
	gfx_rect(x0, y + 2, span + 1, 5, ui_col.line);
	gfx_fill(x0, y + 2, (int)((drive - from) * span / range) + 1, 5, keyed ? ui_col.tx : ui_col.focus);
	gfx_vline(x0 + (int)((ref - from) * span / range), y, 9, ui_col.fg);
	y += 11;

	const char *note;
	sb_init(&b, buf, sizeof buf);
	if (keyed && over) {
		note = TR(PACAL_BODY_OVER_KEYED, "Above factory High. Release PTT to stop.");
	} else if (keyed) {
		note = tall ? TR(PACAL_BODY_READ, "Read the wattmeter. Release PTT to stop.") :
		       TR(PACAL_BODY_RELEASE, "Release PTT to stop.");
	} else if (v->pa_menu == RADIO_PA_MENU_RELEASE) {
		note = TR(PACAL_BODY_RELEASE, "Release PTT to stop.");
	} else if (v->pa_menu_deny != TXDENY_NONE) {
		note = ui_deny_text(v, v->pa_menu_deny, buf, sizeof buf);
	} else if (over) {
		note = TR(PACAL_BODY_OVER, "Above factory High. This can damage the radio.");
	} else if (pc.why != TR_NONE) {
		sb_str(&b, tr(pc.why));
		if (pc.why_level >= 0)
			sb_str(&b, level_name((uint8_t)pc.why_level));
		note = buf;
	} else if (pc.tested) {
		sb_str(&b, TR(PACAL_BODY_TESTED, "Tested. Hold PTT to test again, or press OK to keep it."));
		note = buf;
	} else {
		note = TR(PACAL_BODY_WATCH, "Hold PTT to test. Watch the wattmeter.");
	}
	y = ui_draw_wrapped(L->tiny, note, y, L->hint_y, over || (pc.why != TR_NONE && !keyed) ? ui_col.warn : ui_col.fg);
	if (!keyed && ui_has_action(ACT_NAV_RIGHT) && y + L->tiny->h <= L->hint_y)
		(void)ui_draw_wrapped(L->tiny, TR(PACAL_BODY_STEPS, "Left Right: 10 steps"), y, L->hint_y, ui_col.dim);
	ui_draw_bottom(&ui_st, keyed ? TR(PACAL_HINT_TESTING, "Up Down adjust") :
		       TR(PACAL_HINT_ADJUST, "Up Down adjust  OK done"));
}

static void draw(void)
{
	const ui_layout_t *L = &ui_layout;
	const radio_view_t *v = ui_view();
	char title[32], body[160];
	sbuf_t b;
	static char text[320];	// the text pages (kept off the UI task's stack)
	switch (pc.page) {
	case P_INTRO: {
		sbuf_t t;
		sb_init(&t, text, sizeof text);
		if (!pc.seen) {	// the radio hasn't taken the menu yet (menu_tick waits BUSY_MS for it)
			text_page(TR(PACAL_TITLE, "Power Calibration"), "", "");
			break;
		}
		sb_str(&t, TR(PACAL_BODY_INTRO_LOAD, "Connect a dummy load and a wattmeter."));
		sb_str(&t, "\n");
		sb_str(&t, TR(PACAL_BODY_INTRO_PTT, "The radio sends a carrier only while you hold PTT, for 30 seconds "
			      "at most."));
		sb_str(&t, "\n");
		sb_str(&t, TR(PACAL_BODY_INTRO_WHERE, "Calibrate in a place where you may transmit."));
		sb_str(&t, "\n");
		// Where PTT shares the cable's serial line, a line held low reads as the key
		sb_str(&t, TR(PACAL_BODY_INTRO_CABLE, "Unplug the programming cable."));
		text_page(TR(PACAL_TITLE, "Power Calibration"), text, TR(PACAL_HINT_INTRO, "OK continue  Back exit"));
		break;
	}
	case P_SLOTS:
		// A calibration this firmware couldn't read was not loaded (settings_stats_t.pa_rejected): say so where the
		// user calibrates
		list_page(TR(PACAL_TITLE, "Power Calibration"),
			  ui_svc_pacal_rejected() ? TR(PACAL_BODY_REJECTED, "A calibration from an unsupported build "
						       "was not loaded.") :
			  TR(PACAL_BODY_SLOTS, "Back up and restore from a computer."),
			  TR(PACAL_HINT_SLOTS, "OK open  Back exit"));
		break;
	case P_EMPTY:
		list_page(slot_title(title, sizeof title, TR(PACAL_TITLE_SLOT, "Slot "), ""), NULL,
			  TR(PACAL_HINT_CHOOSE, "OK choose  Back"));
		break;
	case P_FREQ:
	case P_CHECK: {
		gfx_clear(ui_col.bg);
		int y = ui_draw_top(v, &ui_st, NULL, TR(PACAL_TITLE_FREQ, "Frequency")) + 4;
		sb_init(&b, body, sizeof body);
		if (pc.typing) {
			uint32_t d = 1;
			for (uint8_t i = 1; i < pc.digits; i++)
				d *= 10u;
			for (uint8_t i = 0; i < FREQ_DIGITS; i++) {
				if (i == 3)
					sb_chr(&b, '.');
				sb_chr(&b, i < pc.digits ? (char)('0' + pc.typed / d % 10u) : '_');
				d /= d > 1u ? 10u : 1u;
			}
		} else {
			sb_mhz5(&b, pc.page == P_CHECK ? pc.hz : typed_hz());
		}
		big_center(L->large, y, body, pc.typing ? ui_col.focus : ui_col.fg);
		y += L->large->h + 6;
		(void)ui_draw_wrapped(L->tiny, TR(PACAL_BODY_FREQ,
			"Tests use FM, simplex, with no tone."), y, L->hint_y, ui_col.fg);
		ui_draw_bottom(&ui_st, TR(PACAL_HINT_FREQ, "0-9 type  OK next  Back"));
		break;
	}
	case P_LEVELS:
		sb_init(&b, body, sizeof body);
		sb_mhz5(&b, pc.hz);
		sb_str(&b, " MHz");
		if (v->pa_menu_hz == pc.hz && v->pa_menu_deny != TXDENY_NONE) {
			char why[48];
			sb_str(&b, "\n");
			sb_str(&b, ui_deny_text(v, v->pa_menu_deny, why, sizeof why));
		}
		list_page(slot_title(title, sizeof title, TR(PACAL_TITLE_SLOT, "Slot "), ""), body,
			  TR(PACAL_HINT_LEVELS, "OK adjust  Back done"));
		break;
	case P_ADJUST:
		adjust_draw();
		break;
	case P_SAVE: {
		sbuf_t t;
		sb_init(&t, text, sizeof text);
		sb_mhz5(&t, pc.hz);
		sb_str(&t, " MHz\n");
		for (uint8_t l = 0; l < board.power_count; l++) {
			if (!listed(l))
				continue;
			sb_str(&t, level_name(l));
			sb_str(&t, ": ");
			if (pc.work.drive[l] != 0u)
				sb_steps(&t, l, pc.work.drive[l]);
			else
				sb_str(&t, from_table(l) ? TR(PACAL_VALUE_TABLE, "Table") :
				       TR(PACAL_VALUE_FACTORY, "Factory"));
			sb_str(&t, "\n");
		}
		bool block = all_reference(&pc.work) || !shares_block();
		if (all_reference(&pc.work)) {
			sb_str(&t, TR(PACAL_BODY_SAVE_CLEARS, "No level is changed, so this clears the slot."));
			sb_str(&t, " ");
			sb_cleared(&t);
		} else if (!block) {
			// Two slots an older firmware left in one block each serve their own frequency
			sb_str(&t, TR(PACAL_BODY_SAVE, "Channels on exactly this frequency use these levels."));
		} else {
			sb_str(&t, TR(PACAL_BODY_SAVE_BLOCK, "All channels in this 10 MHz block use these levels:"));
			sb_str(&t, "\n");
			sb_block(&t, pc.hz);
		}
		sb_str(&t, block ? "\n" : " ");
		sb_str(&t, TR(PACAL_BODY_SAVE_UNDO, "The values from before are kept for Undo."));
		text_page(slot_title(title, sizeof title, TR(PACAL_TITLE_SAVE, "Save slot "), "?"), text,
			  TR(PACAL_HINT_SAVE, "OK save  Back cancel"));
		break;
	}
	case P_DISCARD:
		list_page(TR(PACAL_TITLE_DISCARD, "Unsaved Changes"),
			  slot_title(body, sizeof body, TR(PACAL_BODY_DISCARD, "Discard the changes to slot "), "?"),
			  TR(PACAL_HINT_CHOOSE, "OK choose  Back"));
		break;
	case P_CLEAR:
		sb_init(&b, body, sizeof body);
		sb_cleared(&b);
		list_page(slot_title(title, sizeof title, TR(PACAL_TITLE_CLEAR, "Clear slot "), "?"), body,
			  TR(PACAL_HINT_CHOOSE, "OK choose  Back"));
		break;
	default:
		break;
	}
}

// ---- the screen ----

static void enter(void)
{
	memset(&pc, 0, sizeof pc);
	pc.open = true;
	pc.open_ms = ui_st.now_ms;
	pc.why = TR_NONE;
	reload();
	radio_req_pa_menu_hold(0);	// PTT does nothing from here until a level is being adjusted
}

static void leave(void)
{
	pc.open = false;
	radio_req_pa_menu_close();	// the radio task applies it before its next request or poll (radio.h)
}

const ui_scr_def_t ui_pacal_screen = {
	.name = "pacal", .draw = draw, .enter = enter, .leave = leave,
};

// ---- "Calibration restored": a computer wrote the slots ----

static settings_pa_profile_t restored[SETTINGS_PA_PROFILES];

static void restored_enter(void)
{
	pc.first = 0;
	if (!ui_svc_pacal_slots(restored))
		memset(restored, 0, sizeof restored);
}

static void restored_draw(void)
{
	static char text[240];
	sbuf_t t;
	sb_init(&t, text, sizeof text);
	sb_str(&t, TR(PACAL_BODY_WROTE, "The computer wrote:"));
	for (uint8_t i = 0; i < SETTINGS_PA_PROFILES; i++) {
		sb_str(&t, "\n");
		sb_str(&t, TR(PACAL_TITLE_SLOT, "Slot "));
		sb_u32(&t, i + 1u, 1);
		sb_str(&t, ": ");
		if (restored[i].hz != 0u)
			sb_mhz5(&t, restored[i].hz);
		else
			sb_str(&t, TR(PACAL_VALUE_EMPTY, "Empty"));
	}
	sb_str(&t, "\n");
	// A restore with its slots kept together (debuglink.md 3.31) undoes as one
	bool together = false;
	for (uint8_t i = 0; i < SETTINGS_PA_PROFILES && !together; i++)
		together = (ui_svc_pacal_undo_together(i) & ~(1u << i)) != 0u;
	sb_str(&t, together ? TR(PACAL_BODY_KEPT_ALL, "The slots from before are kept. Undo in any restored slot brings "
				 "them all back.") :
	       TR(PACAL_BODY_KEPT, "Each slot's values from before are kept, so Undo can bring them back."));
	text_page(TR(PACAL_TITLE_RESTORED, "Calibration Restored"), text, TR(PACAL_HINT_CLOSE, "OK close"));
}

static bool restored_key(const input_event_t *ev)
{
	if (ev->action == ACT_SELECT && ev->gesture == GESTURE_PRESS) {
		ui_pop();
		return true;
	}
	int dir = ev->action == ACT_NAV_UP ? -1 : ev->action == ACT_NAV_DOWN ? 1 : 0;
	if (dir != 0 && (ev->gesture == GESTURE_PRESS || ev->gesture == GESTURE_REPEAT)) {
		if (dir > 0 || pc.first != 0u)
			pc.first = (uint16_t)(pc.first + dir);
		ui_dirty();
		return true;
	}
	return false;
}

const ui_scr_def_t ui_pacal_restored_screen = {
	.name = "pacal-restored", .key = restored_key, .draw = restored_draw, .enter = restored_enter,
};

// ---- every UI tick ----

static void menu_tick(const radio_view_t *v, uint32_t now_ms)
{
	if (v->pa_menu != RADIO_PA_MENU_OFF) {
		pc.seen = true;
	} else if (pc.seen) {
		// Something else took the radio (a retune, a power detour): nothing is armed any more
		ui_go_home();
		ui_toast(TR(PACAL_TOAST_STOPPED, "Calibration stopped"));
		return;
	} else if (now_ms - pc.open_ms > BUSY_MS) {
		ui_pop();
		ui_toast(TR(PACAL_TOAST_BUSY, "Not now: the radio is busy"));
		return;
	}
	if (pc.page == P_CHECK && v->pa_menu_hz == pc.hz) {
		if (v->pa_menu_deny != TXDENY_NONE) {
			toast_deny(v->pa_menu_deny);
			radio_req_pa_menu_hold(0);
			go(P_FREQ);
		} else {
			load_work();	// a slot with no frequency yet: nothing stored
			to_levels(0);
		}
	}
	check_pending(now_ms);
	if (pc.rearm && v->pa_menu != RADIO_PA_MENU_KEYED) {
		pc.rearm = false;
		if (pc.page == P_ADJUST)
			arm();	// the test Back ended has stopped: the next press tests again
	}
	bool keyed = v->pa_menu == RADIO_PA_MENU_KEYED;
	if (keyed != pc.keyed) {
		pc.keyed = keyed;
		if (keyed)
			pc.key_ms = now_ms;
		else
			pc.tested = true;
		ui_dirty();
	}
	if (now_ms - pc.draw_ms >= 250u) {
		pc.draw_ms = now_ms;
		ui_dirty();
	}
}

void ui_pacal_tick(const radio_view_t *v, uint32_t now_ms)
{
	static uint8_t restored_seen;
	// The radio counts the restores and skips 0, which means none yet
	if (v->pa_restored != restored_seen && (restored_seen = v->pa_restored) != 0u) {
		if (ui_frame()->scr != SCR_PACAL && ui_frame()->scr != SCR_PACAL_RESTORED)
			ui_push(SCR_PACAL_RESTORED, 0);
		else if (ui_frame()->scr == SCR_PACAL_RESTORED)
			restored_enter();
	}
	if (ui_frame()->scr == SCR_PACAL)
		menu_tick(v, now_ms);
}

void ui_pacal_status(ui_pacal_status_t *s)
{
	static const char *const names[] = { "intro", "slots", "empty", "freq", "check", "levels", "adjust", "save",
					     "discard", "clear" };
	*s = (ui_pacal_status_t){ .screen = "", .level = "" };
	if (ui_frame()->scr != SCR_PACAL)
		return;
	s->screen = names[pc.page];
	if (pc.page >= P_FREQ)
		s->slot = (uint8_t)(pc.slot + 1u);
	if (pc.page == P_ADJUST) {
		s->level = level_name(pc.level);
		s->steps = (int16_t)steps_from(pc.level, effective(&pc.work, pc.level));
		s->test = pc.keyed;
	}
}
#endif
