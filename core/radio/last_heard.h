// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The radio-wide Last heard list (docs/crucible/last-heard-plan.md): the voice calls the radio decoded, newest first,
// whatever channel, zone or mode they came on. The radio task writes it (radio_sm.c), and other tasks copy an entry at
// a time (radio_get_last_heard). It is in RAM only, and an entry never holds a name from the ID database or a contact.
#ifndef RADIO_LAST_HEARD_H
#define RADIO_LAST_HEARD_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define LAST_HEARD_MAX		20u
#define LAST_HEARD_CALL_LEN	10	// a callsign that came over the air; a DMR alias is cut to it
#define LAST_HEARD_TO_LEN	9	// an M17 destination
#define LAST_HEARD_GONE		0xFFFFFFFFu	// no entry's serial (radio_req_last_heard_row)
#define LAST_HEARD_NO_CODE	0xFFFFu		// last_heard_t.code of a DMR call whose color code isn't known
// Ages past this read as this, so an entry kept for weeks never reads as new when the millisecond clock wraps
#define LAST_HEARD_AGE_MAX_MS	(30u * 24u * 3600u * 1000u)

// last_heard_t.flags
#define LAST_HEARD_PRIVATE	0x01u	// a call to one radio, not to a group
#define LAST_HEARD_ENC		0x02u	// encrypted
#define LAST_HEARD_PLAYED	0x04u	// its audio played
#define LAST_HEARD_VFO		0x08u	// heard on a VFO: number, zone and pos don't apply
#define LAST_HEARD_VFO_B	0x10u	// ... on VFO B
#define LAST_HEARD_LIVE		0x20u	// still being received: at_ms is its start, afterwards its end

typedef struct {
	uint32_t serial;	// 0: empty. Never reused, and kept when the same caller refreshes the entry
	uint32_t rx_hz;
	uint32_t at_ms;
	uint32_t id;		// the caller (DMR, P25, NXDN); 0: a callsign mode or FM
	uint32_t dst;		// the group or radio called (DMR, P25, NXDN)
	uint16_t number;	// the channel, its zone and its place there
	uint16_t zone;
	uint16_t pos;
	uint16_t code;		// CC (or LAST_HEARD_NO_CODE), NAC, RAN, CAN or DG-ID; FM: the channel's TX tone (subtone_t value)
	uint8_t mode;		// radio_mode_t
	uint8_t ts;		// DMR: 1, 2 or 0 not known; FM: the TX tone's type (subtone_t type)
	uint8_t flags;		// LAST_HEARD_*
	char call[LAST_HEARD_CALL_LEN + 1];	// YSF and M17 callsign, DMR talker alias; "" none
	char to[LAST_HEARD_TO_LEN + 1];		// M17 destination
} last_heard_t;

_Static_assert(sizeof(last_heard_t) <= 60, "a Last heard entry is 60 bytes at most");

// The same caller on the same talkgroup, or the same FM channel. The channel of a digital call isn't part of it, and
// neither is the CC, NAC, RAN or CAN
bool last_heard_same(const last_heard_t *a, const last_heard_t *b);

// The observation o is still the call of the entry e, being received. A DMR call entered late can give its slot and
// color code after its caller, or lose them for a moment: o takes from e what it doesn't know
bool last_heard_continues(const last_heard_t *e, last_heard_t *o);

// o is a call from the caller of e, or to its target when both are group calls (FM: on its channel)
bool last_heard_answers(const last_heard_t *e, const last_heard_t *o);

// The observation o becomes the newest entry, or refreshes the entry of the same key, which moves to the top with its
// serial. continuing: the same call as before (its alias, played mark and time stay); once its slot is known, it takes
// the place of an older entry of the same key, with that one's serial. A new entry in a full list drops the oldest.
// *next_serial counts the serials given. o is left as the entry it became. Returns the entry's serial; *changed:
// something shown changed
uint32_t last_heard_note(last_heard_t list[LAST_HEARD_MAX], last_heard_t *o, bool continuing, uint32_t now_ms,
			 uint32_t *next_serial, bool *changed);

// The call of the entry ended now. False: no such entry, or it had ended
bool last_heard_end(last_heard_t list[LAST_HEARD_MAX], uint32_t serial, uint32_t now_ms);

// The index of an entry, or -1
int last_heard_find(const last_heard_t list[LAST_HEARD_MAX], uint32_t serial);

unsigned last_heard_count(const last_heard_t list[LAST_HEARD_MAX]);

// Holds every age at LAST_HEARD_AGE_MAX_MS. True: one was held. Call it at least once a week
bool last_heard_clamp(last_heard_t list[LAST_HEARD_MAX], uint32_t now_ms);

// Milliseconds since the call ended, 0 while it is received
uint32_t last_heard_age(const last_heard_t *e, uint32_t now_ms);

#endif
