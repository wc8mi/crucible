// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch: five fixed numbered favorite slots (ADR 015). Pure list helpers for the radio core and host tests.
// Slots keep their numbers when another is cleared; empty slots are skipped by the scan and not drawn.
#ifndef RADIO_QUICKWATCH_H
#define RADIO_QUICKWATCH_H

#include <stdint.h>
#include <stdbool.h>

#define QUICKWATCH_MAX		5
#define QUICKWATCH_BAR_STEPS	12	// style A: twelve rising meter steps
#define QUICKWATCH_FADE_RECENT_MS	15000u	// solid history → checkered / first blend
#define QUICKWATCH_FADE_OLDER_MS	60000u	// then sparse / second blend, then gone
#define QUICKWATCH_REPLY_HOLD_MS	5000u	// hold reply channel after idle when we just talked
#define QUICKWATCH_MARKER_GUARD_MS	3000u	// Auto: ignore other-slot calls this long after a hand move
#define QUICKWATCH_FM_OPEN_MS	1000u	// FM with no tone: continuous open squelch before it counts as a call (same as RADIO_FM_CALL_MS)

// Packed codeplug record (CODEPLUG_KEY_QUICKWATCH): 5 slots x 8 bytes (slot i at offset 8*i; empty = zeros)
#define QUICKWATCH_REC_SLOT	8u
#define QUICKWATCH_REC_LEN	(QUICKWATCH_MAX * QUICKWATCH_REC_SLOT)

enum {
	QUICKWATCH_EMPTY = 0,
	QUICKWATCH_CHANNEL = 1,
	QUICKWATCH_VFO = 2,
};

// Stage 2 post-TX mini-scan (radio_sm drives the phases)
enum {
	QW_MINI_OFF = 0,
	QW_MINI_CHECK,		// listen on the TX pin for a reply before leaving
	QW_MINI_PASS,		// one walk of the other pins
	QW_MINI_HOLD,		// back on the reply pin; ≤5 s after idle then resume Auto
};

// History fade age for a pin's peak (style A): none, recent, older
enum {
	QW_FADE_NONE = 0,
	QW_FADE_RECENT = 1,
	QW_FADE_OLDER = 2,
};

typedef struct {
	uint8_t kind;		// QUICKWATCH_*
	uint16_t zone;		// channel: zone index
	uint16_t pos;		// channel: zone position; VFO: which (0 or 1)
	uint16_t number;	// channel record number (0 for VFO)
	uint32_t rx_hz;		// VFO: frequency to restore (0 = live VFO at scan time)
	uint8_t mode;		// VFO: radio_mode_t snapshot
} quickwatch_pin_t;

// Runtime signal memory (not packed into CODEPLUG_KEY_QUICKWATCH)
typedef struct {
	uint8_t peak;		// strongest real-call reading on this slot (0 = none; 1..80 ≈ dBm map)
	uint8_t live;		// current strength while this slot is the stop (0 = quiet; same scale)
	uint8_t live_dim;	// 1: live is interference (not a real call) — dim bar, no history
	uint8_t floor;		// slow quiet average for bar zero (RAM only; 0 = unset)
	uint32_t heard_ms;	// last time a real call was noted on this slot (0 = never)
	uint32_t fm_open_ms;	// when FM no-tone squelch first opened continuously (0 = quiet / gap)
} quickwatch_signal_t;

typedef struct {
	quickwatch_pin_t pin[QUICKWATCH_MAX];
	quickwatch_signal_t sig[QUICKWATCH_MAX];
	uint8_t count;		// filled slots (sparse: pin[i] may be empty while count < MAX)
	uint8_t at;		// current stop while SCAN_QUICK runs (0..MAX-1)
	bool one_pass;		// stop after one walk of the filled set (post-TX mini-scan hook)
	uint8_t pass_left;	// remaining successful steps when one_pass (0 = continuous or done)
	uint8_t mini;		// QW_MINI_*
	uint8_t reply_at;	// slot index we transmitted on
	uint8_t skip_at;	// slot left out of the mini pass (same as reply_at while QW_MINI_PASS)
	uint32_t hold_idle_ms;	// when the reply channel went idle (0 = still active); hold ends +5 s
	bool held;		// Hold: marker stays until Release hold; Auto otherwise
	uint8_t ptt_at;		// marker: where PTT talks (and Auto follows calls)
	uint32_t marker_guard_ms;	// now_ms when the operator last moved the marker by hand (0 = none)
	bool marker_frozen;	// slot menu, picker or Last heard is open: Auto does not move the marker
	bool unread;		// the stored list couldn't be read: empty here, and never written back
	bool ptt_inhibit;	// Empty, picker, Last heard page, or Missing slot: PTT does not key
} quickwatch_t;

void quickwatch_clear(quickwatch_t *qw);
uint8_t quickwatch_count(const quickwatch_t *qw);
bool quickwatch_slot_filled(const quickwatch_t *qw, uint8_t index);
// Lowest free slot index, or -1 when full
int quickwatch_lowest_free(const quickwatch_t *qw);
// First filled slot at or after `from` (wrapping through MAX). -1 when empty
int quickwatch_first_filled(const quickwatch_t *qw, uint8_t from);

// Index of a matching pin, or -1
int quickwatch_find_channel(const quickwatch_t *qw, uint16_t number);
int quickwatch_find_vfo(const quickwatch_t *qw, uint32_t rx_hz);

// Pin into the lowest free slot. -1 if already pinned or full. Returns the slot index (0..4)
int quickwatch_pin_channel(quickwatch_t *qw, uint16_t zone, uint16_t pos, uint16_t number);
int quickwatch_pin_vfo(quickwatch_t *qw, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode);
// Place into a specific slot (replaces). -1 if slot out of range, duplicate elsewhere, or bad args
int quickwatch_set_channel(quickwatch_t *qw, uint8_t slot, uint16_t zone, uint16_t pos, uint16_t number);
int quickwatch_set_vfo(quickwatch_t *qw, uint8_t slot, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode);

// Clear a slot without renumbering the others. Adjusts at/ptt_at/reply_at when needed
bool quickwatch_unpin_at(quickwatch_t *qw, uint8_t index);
bool quickwatch_unpin_channel(quickwatch_t *qw, uint16_t number);
bool quickwatch_unpin_vfo(quickwatch_t *qw, uint32_t rx_hz);
// Exchange two filled slots' contents (Move up / Move down)
bool quickwatch_swap(quickwatch_t *qw, uint8_t a, uint8_t b);

// Next filled index after `from` (wrapping through MAX). -1 when empty. skip_at: leave that index out when < MAX
int quickwatch_next(const quickwatch_t *qw, uint8_t from);
int quickwatch_next_skip(const quickwatch_t *qw, uint8_t from, uint8_t skip_at);

// A real call (D7): raises peak, bright live, stamps heard_ms for history fade
void quickwatch_note_signal(quickwatch_t *qw, uint8_t index, uint8_t peak, uint32_t now_ms);
// Live bar only, for tests: updates peak/heard like a real call when live != 0
void quickwatch_note_live(quickwatch_t *qw, uint8_t index, uint8_t live, uint32_t now_ms);
// Carrier/sync that is not a real call: dim live bar, leave peak/heard_ms alone
void quickwatch_note_interference(quickwatch_t *qw, uint8_t index, uint8_t live);
void quickwatch_clear_live(quickwatch_t *qw, uint8_t index);
// Quiet reading: seed/update the slot's noise floor (bar zero only; does not decide activity)
void quickwatch_note_quiet(quickwatch_t *qw, uint8_t index, uint8_t reading);

// Map a reading onto twelve bar steps. When floor > 0 it is the zero of the bar (ADR 015 D7)
uint8_t quickwatch_bar_steps(uint8_t reading);
uint8_t quickwatch_bar_steps_floor(uint8_t reading, uint8_t floor);
// Age of the last real call on this slot: none, recent, older (style A fade)
uint8_t quickwatch_fade_age(const quickwatch_signal_t *sig, uint32_t now_ms);

// Pack / unpack the codeplug record. Old dense records read as slots 1..N. Signal memory is not stored
uint16_t quickwatch_pack(const quickwatch_t *qw, uint8_t *out, uint16_t cap);
void quickwatch_unpack(quickwatch_t *qw, const uint8_t *in, uint16_t len);

#endif
