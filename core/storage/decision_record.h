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
	DECISION_UNKNOWN,	// cannot tell: a unit can't be read or settled, two equal numbers, or an entry that says so
	DECISION_NEWER,		// written by newer firmware: never changed
} decision_state_t;

typedef struct {
	uint32_t base;		// the first of the two erase units
	decision_state_t state;
	uint8_t live;		// DECISION_MADE: the unit that answers
	uint8_t target, slot;	// the unit and the place in it that decision_write fills
	bool settled[2];	// read, and settled, by decision_start or by a recovery since
	bool ready;		// prepared, and decision_write has not finished: if that failed, the answer may have landed
	bool failed;		// the flash failed: only decision_start may follow
	uint8_t answer;		// DECISION_MADE: the caller's own value and the identity stored with it
	uint8_t id[DECISION_ID_LEN];
	uint32_t number;	// the highest entry number seen
} decision_t;

// At each start, before the answer is used: settle what a cut left, then read. base: two erase units of STORAGE_SECTOR
// bytes next to each other, that nothing else writes. A place the flash can't have gives "cannot tell" and refuses all
// writes, and so does flash with replace whose settled() is missing or false. The other two calls need this one first, on
// the same decision_t. When settled() turns false later, the next of them sets state to DECISION_UNKNOWN and refuses
void decision_start(decision_t *d, uint32_t base);
// Free the unit for the next entry, before anything the next answer names is touched. The answer stays as it is. False:
// refused (a newer format, no unit to rely on, NOR flash that can't be read or is full of cut recoveries, no number left,
// no decision_start since a failure) or a flash error. Calling it again before decision_write is allowed: it starts over.
// The caller must not hold the shared storage buffer (storage_buffer_acquire): a recovery may need it
bool decision_prepare(decision_t *d);
// Write the new answer, after decision_prepare and once what it names is complete. True: written. False with ready false:
// this call wrote nothing, and the next good start gives the result before. False with ready true: the write began, and
// only the next decision_start tells whether it landed. ready says so until then, whatever is called in between. state
// stays the result before, or is DECISION_UNKNOWN when settled() turned false
bool decision_write(decision_t *d, uint8_t answer, const uint8_t id[DECISION_ID_LEN]);

#endif
