// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What a read or a write of the codeplug answers (docs/spec/codeplug-settings.md 4.1). A failed read is an answer of its
// own: a caller that takes it for "not there" writes over what it couldn't see. Both types are structs, so neither is a
// bool, a length or a count by accident: every caller says what each answer means to it
#ifndef CODEPLUG_RESULT_H
#define CODEPLUG_RESULT_H

#include <stdbool.h>
#include <stdint.h>

// On a function whose answer must be used. gcc takes it on a function, not on a type
#define CP_CHECK	__attribute((warn_unused_result))

typedef struct {
	int32_t v;	// a value (a length, a count, a number) from 0 up, or one of the two below
} cp_got_t;

#define CP_NOT_THERE_	(-1)
#define CP_UNREAD_	(-2)

static inline cp_got_t cp_got(int32_t v) { return (cp_got_t){ v }; }
static inline cp_got_t cp_not_there(void) { return (cp_got_t){ CP_NOT_THERE_ }; }
static inline cp_got_t cp_unread(void) { return (cp_got_t){ CP_UNREAD_ }; }

static inline bool cp_good(cp_got_t g) { return g.v >= 0; }
static inline bool cp_absent(cp_got_t g) { return g.v == CP_NOT_THERE_; }
static inline bool cp_is_unread(cp_got_t g) { return g.v == CP_UNREAD_; }
static inline int cp_value(cp_got_t g) { return (int)g.v; }	// only after cp_good

typedef enum {
	CP_DONE,	// saved, or nothing to change
	CP_NOT_THERE,	// nothing changed: what the edit works on doesn't exist
	CP_UNREAD,	// nothing changed: something the edit depends on can't be read
	CP_NO_ROOM,	// nothing changed: it doesn't fit
	CP_REFUSED,	// nothing changed: not a valid edit, or the flash isn't ours to write now
	CP_NOT_SAVED,	// a write failed: the old data, the new, or finished later from the journal
} cp_code_t;

typedef struct {
	uint8_t code;	// cp_code_t
} cp_put_t;

static inline cp_put_t cp_put(cp_code_t c) { return (cp_put_t){ (uint8_t)c }; }
static inline cp_code_t cp_code(cp_put_t p) { return (cp_code_t)p.code; }
static inline bool cp_done(cp_put_t p) { return p.code == CP_DONE; }
// A write may only go on after this answer: a writer that needs a value which isn't there answers NOT_THERE itself
static inline cp_put_t cp_stop(cp_got_t g) { return cp_put(cp_is_unread(g) ? CP_UNREAD : CP_NOT_THERE); }

// A failed read taken for "not there": right where the answer is only shown or a default stands in for it, never on the
// way to a write (tools/check_codeplug_reads.py). As yes or no, as a length (-1: none), as a count
static inline bool unread_as_absent(cp_got_t g) { return cp_good(g); }
static inline int unread_as_no_length(cp_got_t g) { return cp_good(g) ? cp_value(g) : -1; }
static inline int unread_as_none(cp_got_t g) { return cp_good(g) ? cp_value(g) : 0; }

#endif
