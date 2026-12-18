// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch Stage 1 (Regula u247): pin up to five channels or VFO frequencies and scan only that set.
// Pure list helpers for the radio core and host tests. Stage 2 (signal bars / Auto-Manual) and Stage 3
// (last-heard per row, shared with u184) are not here yet; leave SCAN_QUICK hooks in the scan engine.
#ifndef RADIO_QUICKWATCH_H
#define RADIO_QUICKWATCH_H

#include <stdint.h>
#include <stdbool.h>

#define QUICKWATCH_MAX		5

// Packed codeplug record (CODEPLUG_KEY_QUICKWATCH): 5 slots x 8 bytes
#define QUICKWATCH_REC_SLOT	8u
#define QUICKWATCH_REC_LEN	(QUICKWATCH_MAX * QUICKWATCH_REC_SLOT)

enum {
	QUICKWATCH_EMPTY = 0,
	QUICKWATCH_CHANNEL = 1,
	QUICKWATCH_VFO = 2,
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
	uint8_t peak;		// strongest reading seen on this pin (0 = none; higher = stronger)
	uint32_t heard_ms;	// last time a signal was noted on this pin (0 = never)
} quickwatch_signal_t;

typedef struct {
	quickwatch_pin_t pin[QUICKWATCH_MAX];
	quickwatch_signal_t sig[QUICKWATCH_MAX];	// Stage 2 fade: peak + age per pin
	uint8_t count;		// used slots (dense: pins[0..count)
	uint8_t at;		// current stop while SCAN_QUICK runs
	bool one_pass;		// stop after one walk of the pinned set (post-TX mini-scan hook)
	uint8_t pass_left;	// remaining successful steps when one_pass (0 = continuous or done)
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

// Next used index after `from` (wrapping). -1 when empty
int quickwatch_next(const quickwatch_t *qw, uint8_t from);

// Stage 2 fade hook: raise peak if stronger and stamp heard_ms when signal is present
void quickwatch_note_signal(quickwatch_t *qw, uint8_t index, uint8_t peak, uint32_t now_ms);

// Pack / unpack the codeplug record (len bytes, at most QUICKWATCH_REC_LEN). Signal memory is not stored
uint16_t quickwatch_pack(const quickwatch_t *qw, uint8_t *out, uint16_t cap);
void quickwatch_unpack(quickwatch_t *qw, const uint8_t *in, uint16_t len);

#endif
