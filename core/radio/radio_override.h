// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The talk target taken from a Last heard entry, in place of the channel's own while the operator answers a call
// (docs/spec/radio-features.md 2.2b). It is kept apart from the channel, the VFO memory, the settings and the dialed
// target, and names the channel it belongs to, so it can't be used on another one
#ifndef RADIO_OVERRIDE_H
#define RADIO_OVERRIDE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "codeplug/codeplug.h"
#include "config.h"

#define RADIO_OVERRIDE_CHANNEL	0xFFFFu	// a code: the channel's own

enum { RADIO_OVERRIDE_NONE, RADIO_OVERRIDE_HIGHLIGHT, RADIO_OVERRIDE_JUMP };

typedef struct {
	uint32_t rx_hz, tx_hz;	// the channel it belongs to, with number and mode
	uint32_t dst;		// DMR, P25, NXDN: the group, or the radio of a private call. NXDN 0: a call by RAN alone
	uint16_t number;	// 0: a VFO
	uint16_t tx_code;	// color code, NAC, RAN, CAN or DG-ID sent; RADIO_OVERRIDE_CHANNEL
	uint16_t rx_code;	// ... and received
	uint8_t mode;		// radio_mode_t
	uint8_t ts;		// DMR: timeslot 1 or 2, 0 the channel's
	uint8_t owner;		// RADIO_OVERRIDE_*
	bool priv;		// a call to one radio
	bool vfo_b;		// number 0: VFO B
	char to[10];		// M17: the destination
} radio_override_t;

#if CONFIG_LAST_HEARD
// Radio task only. NULL ends it
void radio_override_set(const radio_override_t *o);
// The one in force (owner RADIO_OVERRIDE_NONE: none), whatever the channel
const radio_override_t *radio_override(void);
// The one in force on this channel, NULL if there is none
const radio_override_t *radio_override_for(const channel_t *ch, uint16_t number);
// The VFO in use: a target of the other one does not apply
void radio_override_vfo(bool b);
// Both answer the same call: what is sent is what was shown
bool radio_override_same(const radio_override_t *a, const radio_override_t *b);
// The codes to use on a channel with receive code rx (any: it hears every code) and transmit code tx, for a call heard
// with `heard`. False: the code to send to that system is not known
bool radio_override_codes(radio_override_t *o, uint16_t heard, uint16_t rx, uint16_t tx, bool any);
#else
static inline const radio_override_t *radio_override_for(const channel_t *ch, uint16_t number)
{
	(void)ch; (void)number;
	return NULL;
}
#endif

#endif
