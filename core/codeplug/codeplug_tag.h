// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Channel tags (docs/spec/channel-modes.md 2): a key in the codeplug settings area that makes a codeplug channel one
// of another kind (a digital mode the open-firmware record can't say). Built in every configuration, so a channel of a
// kind the build doesn't run is an unsupported mode, never a plain DMR channel. Knows no kind's fields: a kind's
// parameter block is opaque bytes here, fetched and decoded by its mode module. Every call takes storage_lock
#ifndef RFOUNDRY_CODEPLUG_TAG_H
#define RFOUNDRY_CODEPLUG_TAG_H

#include <stdint.h>
#include <stdbool.h>
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_modes.h"
#include "codeplug/codeplug_result.h"

// The tag's header (2.1): kind, system, name check (2), flags; with CODEPLUG_TAG_FALLBACK the fallback channel (2) and
// its name check (2) follow; then the kind's parameter block
#define CODEPLUG_TAG_HDR	5u
#define CODEPLUG_TAG_FB_LEN	4u
#define CODEPLUG_TAG_HEAD_MAX	(CODEPLUG_TAG_HDR + CODEPLUG_TAG_FB_LEN)
#define CODEPLUG_SYSTEM_NONE	0xFFu	// no system
// The kind a channel reads as (channel_t.kind) when its tag is another editor's (2.5): a mode this firmware doesn't
// run, so the channel is unsupported. Never stored: the tag keeps its own kind byte
#define CODEPLUG_KIND_OTHER	0xFEu

// Flags: the low four bits are common to every kind, the high four the kind's own
#define CODEPLUG_TAG_TX		0x01u	// transmit allowed (clear: receive only, so a zeroed tag never transmits)
#define CODEPLUG_TAG_BASE_OWN	0x02u	// the base record stands on its own: any record shape (a mixed channel's FM)
#define CODEPLUG_TAG_FALLBACK	0x04u	// a fallback channel follows the header
#define CODEPLUG_TAG_COMMON	0x0Fu	// bit 3 is reserved: written 0, kept as found

typedef struct {
	uint8_t kind;
	uint8_t system;		// key CODEPLUG_KEY_SYSTEM + system, or CODEPLUG_SYSTEM_NONE
	uint8_t flags;
	uint16_t check;		// the channel's name check
	uint16_t fb_chan;	// with CODEPLUG_TAG_FALLBACK: the fallback channel, 0 = none (else: the system's)
	uint16_t fb_check;	// its name check
	uint16_t len;		// the stored value's length; the parameter block is what follows the header
} codeplug_tag_t;

// FNV-1a (32 bit) over a name as a channel record stores it (16 octets, NUL padded), the halves XORed (2.2)
uint16_t codeplug_name_check(const char *name);

// The tag stored at channel number, as stored (whether live or not); NOT_THERE when none or too short to be one
CP_CHECK cp_got_t codeplug_tag_read(uint16_t number, codeplug_tag_t *t);
// Whether a tag is live for a channel record of this name, mode and receive-only bit (2.3)
bool codeplug_tag_live(const codeplug_tag_t *t, const char *name, uint8_t mode, bool rx_only);
// Where the parameter block starts in the stored value
static inline uint16_t codeplug_tag_params_at(const codeplug_tag_t *t)
{
	return (t->flags & CODEPLUG_TAG_FALLBACK) != 0 ? CODEPLUG_TAG_HEAD_MAX : CODEPLUG_TAG_HDR;
}

// A channel read by codeplug_channel (ch->kind set): its kind's parameter block into buf, at most cap bytes. The
// block's stored length, NOT_THERE when the channel has no live tag of that kind under that name any more. A block longer
// than cap is cut (the length says so). buf needs CODEPLUG_TAG_HEAD_MAX bytes more than cap: the value is read whole
CP_CHECK cp_got_t codeplug_tag_params(uint16_t number, const channel_t *ch, uint8_t *buf, uint16_t cap);

// Write channel number's tag alone: t's kind, system, flags and fallback, the check of name, then len bytes of params.
// For a channel record already written for it (an import, the base record rule, 2.3); a channel and its tag together
// are codeplug_set_channel_tag
CP_CHECK cp_put_t codeplug_tag_write(uint16_t number, const char *name, const codeplug_tag_t *t, const uint8_t *params,
				     uint16_t len);
// Remove channel number's tag; DONE when none is left
CP_CHECK cp_put_t codeplug_tag_remove(uint16_t number);

// Another editor's tag layout (2.5): whether this codeplug shows its signs, and how many tags gave them
CP_CHECK cp_got_t codeplug_tag_other_layout(uint16_t *tags);	// 1 or 0

// Store ch at number with a tag made of a mode's own fields: t's kind (ch's), system, flags and fallback, and params over
// what the channel's tag of that kind has now (a block longer than this firmware writes keeps its later bytes)
CP_CHECK cp_put_t codeplug_set_channel_tag(uint16_t number, const channel_t *ch, const codeplug_tag_t *t,
					   const uint8_t *params, uint16_t len);

// --- For codeplug.c, under storage_lock ---
// Whether the area holds any tag at all, and whether it holds a value, tag or not, at number
CP_CHECK cp_got_t codeplug_tag_any(void);	// 1 or 0
CP_CHECK cp_got_t codeplug_tag_stored(uint16_t number);	// its length
// A live tag applied to a channel just read (kind, system, receive only); nothing for an untagged one. When the tag
// can't be read the channel stays as its record says, with tag_unread set. A codeplug with no tag at all pays one walk
// of the tag keys per change of codeplug_kv_serial()
void codeplug_tag_apply(uint16_t number, channel_t *ch);

// Where a channel write takes its tag from, when not from the tag stored at the number: another channel (a copy: that
// channel's whole tag), or a mode's own fields
typedef struct {
	uint16_t number;	// the channel copied, 0: tag and params instead
	const char *name;	// its stored name
	const codeplug_tag_t *tag;
	const uint8_t *params;
	uint16_t len;
} codeplug_tag_from_t;
#define CODEPLUG_TAG_VALUE_MAX	(CODEPLUG_TAG_HEAD_MAX + 64u)	// the longest value this firmware writes
enum {
	CODEPLUG_TAG_P_NONE,	// nothing: there is none, or a stale one kept as found
	CODEPLUG_TAG_P_REMOVE,
	CODEPLUG_TAG_P_WRITE,
};
typedef struct {
	uint8_t act;
	bool base_own;		// the record to write is a channel of its own, else it must be DMR, receive only
	bool loses_own;		// the stored record is one, and what is planned for its tag no longer fits it
	uint16_t len;		// of v, CODEPLUG_KV_HEAD with it
	uint8_t v[CODEPLUG_TAG_VALUE_MAX];
} codeplug_tag_plan_t;
// What a write of ch at number does to the tag there (2.4), every read it needs done before anything is written.
// old_name: the name of the channel stored there, NULL for a free number. from may be NULL. Not DONE: the write must not
// be made (a tag that can't be read, a copy's source without a tag of ch's kind under its name)
CP_CHECK cp_put_t codeplug_tag_plan(codeplug_tag_plan_t *p, uint16_t number, const channel_t *ch, const char *old_name,
				    const codeplug_tag_from_t *from);
CP_CHECK cp_put_t codeplug_tag_carry_out(const codeplug_tag_plan_t *p, uint16_t number);

#endif
