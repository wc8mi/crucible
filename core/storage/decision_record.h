// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The decision record (docs/spec/decision-record.md): two erase units that name one answer, so that a change of any size
// takes effect all at once. A power cut leaves the previous answer or the new one. A unit that can't be read leaves
// "cannot tell", never a guess. Nothing calls this yet. No RTOS here: the caller's task waits for the flash.
#ifndef RFOUNDRY_DECISION_RECORD_H
#define RFOUNDRY_DECISION_RECORD_H

#include <stdbool.h>
#include <stdint.h>

#define DECISION_ID_LEN		16u

typedef enum {
	DECISION_NONE,		// both units read and no entry counts: never decided
	DECISION_MADE,
	DECISION_UNKNOWN,	// cannot tell: a unit can't be read or settled, two equal numbers, or a raised note
	DECISION_NEWER,		// written by newer firmware: never changed
} decision_state_t;

typedef struct {
	uint32_t base;		// the first of the two erase units
	decision_state_t state;
	uint8_t live;		// DECISION_MADE: the unit that answers
	uint8_t target;		// the unit decision_write fills
	bool ready;		// decision_prepare succeeded and nothing was written since
	bool failed;		// the flash failed: only decision_start may follow
	uint8_t answer;		// DECISION_MADE: the caller's own value and the identity stored with it
	uint8_t id[DECISION_ID_LEN];
	uint32_t number;	// the highest entry number seen
} decision_t;

// At each start, before the answer is used: settle what a cut left, then read
void decision_start(decision_t *d, uint32_t base);
// Free the unit for the next entry, before anything the next answer names is touched. The answer stays as it is. False:
// refused (a newer format, neither unit readable, no decision_start since a failure) or a flash error
bool decision_prepare(decision_t *d);
// Write the new answer, after decision_prepare and once what it names is complete. False with ready set: the write may
// have landed, and only the next decision_start tells
bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN]);

#endif
