// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch (Regula u247): pin up to five channels or VFO frequencies and scan only that set.
// Pure list helpers for the radio core and host tests. Stage 2: signal bars (style A), history fade,
// post-TX mini-scan and reply hold. Stage 3 (last-heard per row, shared with u184) is not here yet.
#ifndef RADIO_QUICKWATCH_H
#define RADIO_QUICKWATCH_H

#include <stdint.h>
#include <stdbool.h>

#define QUICKWATCH_MAX		5
#define QUICKWATCH_BAR_STEPS	12	// style A: twelve rising meter steps
#define QUICKWATCH_FADE_RECENT_MS	15000u	// solid history → checkered / first blend
#define QUICKWATCH_FADE_OLDER_MS	60000u	// then sparse / second blend, then gone
#define QUICKWATCH_REPLY_HOLD_MS	5000u	// hold reply channel after idle when we just talked

// Packed codeplug record (CODEPLUG_KEY_QUICKWATCH): 5 slots x 8 bytes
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

// Runtime signal memory for Stage 2 fading bars (not packed into CODEPLUG_KEY_QUICKWATCH)
typedef struct {
	uint8_t peak;		// strongest reading seen on this pin (0 = none; 1..80 ≈ dBm map)
	uint8_t live;		// current strength while this pin is the stop (0 = quiet; same scale)
	uint32_t heard_ms;	// last time a signal was noted on this pin (0 = never)
} quickwatch_signal_t;

typedef struct {
	quickwatch_pin_t pin[QUICKWATCH_MAX];
	quickwatch_signal_t sig[QUICKWATCH_MAX];	// Stage 2 fade: peak + live + age per pin
	uint8_t count;		// used slots (dense: pins[0..count)
	uint8_t at;		// current stop while SCAN_QUICK runs
	bool one_pass;		// stop after one walk of the pinned set (post-TX mini-scan hook)
	uint8_t pass_left;	// remaining successful steps when one_pass (0 = continuous or done)
	// Stage 2 mini-scan / reply hold (runtime only)
	uint8_t mini;		// QW_MINI_*
	uint8_t reply_at;	// pin index we transmitted on
	uint8_t skip_at;	// pin left out of the mini pass (same as reply_at while QW_MINI_PASS)
	uint32_t hold_idle_ms;	// when the reply channel went idle (0 = still active); hold ends +5 s
	bool manual;		// Auto (false) vs Manual pin stepping (UI)
	uint8_t ptt_at;		// pin PTT answers on (last call / stick); UI ">" marker
} quickwatch_t;

void quickwatch_clear(quickwatch_t *qw);
uint8_t quickwatch_count(const quickwatch_t *qw);

// Index of a matching pin, or -1
int quickwatch_find_channel(const quickwatch_t *qw, uint16_t number);
int quickwatch_find_vfo(const quickwatch_t *qw, uint32_t rx_hz);

// Pin the current channel or VFO frequency. -1 if already pinned or the list is full (QUICKWATCH_MAX)
int quickwatch_pin_channel(quickwatch_t *qw, uint16_t zone, uint16_t pos, uint16_t number);
int quickwatch_pin_vfo(quickwatch_t *qw, uint8_t vfo_idx, uint32_t rx_hz, uint8_t mode);

bool quickwatch_unpin_at(quickwatch_t *qw, uint8_t index);
bool quickwatch_unpin_channel(quickwatch_t *qw, uint16_t number);
bool quickwatch_unpin_vfo(quickwatch_t *qw, uint32_t rx_hz);

// Next used index after `from` (wrapping). -1 when empty. skip_at: leave that index out when < count (mini-scan)
int quickwatch_next(const quickwatch_t *qw, uint8_t from);
int quickwatch_next_skip(const quickwatch_t *qw, uint8_t from, uint8_t skip_at);

// Stage 2: raise peak if stronger, set live, stamp heard_ms when signal is present. live 0 clears the live bar only
void quickwatch_note_signal(quickwatch_t *qw, uint8_t index, uint8_t peak, uint32_t now_ms);
void quickwatch_note_live(quickwatch_t *qw, uint8_t index, uint8_t live, uint32_t now_ms);
void quickwatch_clear_live(quickwatch_t *qw, uint8_t index);

// Map a 0..80 peak/live reading to 0..QUICKWATCH_BAR_STEPS lit steps
uint8_t quickwatch_bar_steps(uint8_t reading);
// History fade tier for a pin at now_ms (QW_FADE_*)
uint8_t quickwatch_fade_age(const quickwatch_signal_t *sig, uint32_t now_ms);

// Pack / unpack the codeplug record (len bytes, at most QUICKWATCH_REC_LEN). Signal memory is not stored
uint16_t quickwatch_pack(const quickwatch_t *qw, uint8_t *out, uint16_t cap);
void quickwatch_unpack(quickwatch_t *qw, const uint8_t *in, uint16_t len);

#endif
