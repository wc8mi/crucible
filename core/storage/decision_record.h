// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The decision record (design 195, section 2): two erase units that name one answer. Each unit holds one entry (body,
// steps, seal) and room for one note "cannot be trusted". The highest step written decides: odd means the entry counts.
// A cut at any write leaves the previous answer, the new one or "cannot tell", never another one.
#ifndef RFOUNDRY_DECISION_RECORD_H
#define RFOUNDRY_DECISION_RECORD_H

#include <stdbool.h>
#include <stdint.h>

#define DECISION_ID_LEN		16u

typedef enum {
	DECISION_NONE,		// both units read, no entry counts: never decided
	DECISION_MADE,
	DECISION_UNKNOWN,	// cannot tell: a unit can't be read, two equal numbers, or a raised note
	DECISION_NEWER,		// a newer format: never overwritten
} decision_state_t;

typedef struct {
	uint32_t base;		// first of the two erase units
	decision_state_t state;
	uint8_t live;		// the unit that answers (DECISION_MADE)
	uint8_t target;		// the unit decision_write fills (decision_prepare)
	bool noted;		// decision_prepare raised a note on the other unit: canceled by decision_write
	uint8_t answer;
	uint32_t number;
	uint8_t id[DECISION_ID_LEN];
} decision_t;

// Settle what a cut left, then read. At each start, before the answer is used
void decision_start(decision_t *d, uint32_t base);
// Free the unit for the next entry, before anything the answer names is touched. Both units are wiped when nothing was ever
// decided. false: refused (newer format, neither unit readable) or a flash error
bool decision_prepare(decision_t *d);
// The new answer. false: not known until the next start settles it
bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN]);

#endif
