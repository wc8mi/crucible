// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// NXDN conventional channels in the codeplug (docs/spec/nxdn-codeplug.md): the codec from the stored bytes to a plain
// struct the radio core sets the NXDN engine up from. Bytes in, values out: no engine here. Built with CONFIG_NXDN
#ifndef RFOUNDRY_NXDN_CODEPLUG_H
#define RFOUNDRY_NXDN_CODEPLUG_H

#include <stdint.h>
#include <stdbool.h>
#include "codeplug/codeplug.h"

#define NXDN_CP_RAN_MAX		63u
#define NXDN_CP_TX_RAN_SET	0x80u	// a stored TX RAN holds a value (clear: the default)
#define NXDN_CP_TX_RAN_DEFAULT	1u	// the TX RAN where the RX RAN is "every RAN"
#define NXDN_CP_GROUP_DEFAULT	1u	// the group of a contact whose ID is out of range
#define NXDN_CP_GROUP_NULL	0u	// no contact: a RAN-only call to the Null Group ID (TS 1-B 8.1.1.1)
#define NXDN_CP_ID_ALL		0xFFFFu	// the all-call contact's group (every group, every unit)
#define NXDN_CP_UNIT_MAX	65519u	// the IDs above are special (TS 1-B)

// What a contact calls on NXDN (2): a group 1-65519 its group, a private contact 1-65519 a unit, the all-call contact
// (or a group of 65535) group 65535, every group; any other ID (0, the special 65520-65534, past 65535) group 1. The
// radio core and the channel editor both read a contact through it (u93)
static inline void nxdn_cp_contact_target(const contact_t *c, uint16_t *target, bool *unit)
{
	*target = NXDN_CP_GROUP_DEFAULT;
	*unit = false;
	if (c->type == CONTACT_ALL_CALL || (c->type != CONTACT_PRIVATE && c->id == NXDN_CP_ID_ALL)) {
		*target = NXDN_CP_ID_ALL;
	} else if (c->id >= 1u && c->id <= NXDN_CP_UNIT_MAX) {
		*target = (uint16_t)c->id;
		*unit = c->type == CONTACT_PRIVATE;
	}
}

// Whether a contact calls its own ID on NXDN: false for one the rule above turns into group 1 (the channel editor's
// picker refuses it)
static inline bool nxdn_cp_contact_fits(const contact_t *c)
{
	uint16_t target;
	bool unit;
	nxdn_cp_contact_target(c, &target, &unit);
	return c->type == CONTACT_ALL_CALL || target == c->id;
}

// A conventional channel's parameter block (2)
#define NXDN_CP_CONV_LEN	3u
#define NXDN_CP_4800		0x04u	// byte 0: 4800 bit/s, else 9600
enum { NXDN_SQUELCH_RAN, NXDN_SQUELCH_SELECTIVE };
typedef struct {
	bool rate9600;
	uint8_t rx_ran;		// 0: every RAN
	uint8_t tx_ran;
	uint8_t squelch;	// NXDN_SQUELCH_*
} nxdn_conv_t;

// Decode len bytes of a block (a short one, or none, takes the defaults); never fails: a value out of range is read as
// its default
void nxdn_conv_decode(const uint8_t *b, int len, nxdn_conv_t *out);
// The block for c (NXDN_CP_CONV_LEN bytes): a TX RAN equal to its default is stored as "default"
void nxdn_conv_encode(const nxdn_conv_t *c, uint8_t out[NXDN_CP_CONV_LEN]);
// The radio-wide unit ID from the kind's record (len bytes, -1 = none): when unset or out of range the DMR ID where it
// fits, else 1
uint16_t nxdn_unit_id_decode(const uint8_t *b, int len, uint32_t dmr_id);
// The radio's own unit ID from the codeplug: the radio-wide NXDN record, else the DMR ID, else 1. A channel without an
// ID of its own and the VFO send this one
uint16_t nxdn_radio_unit_id(void);
// The radio-wide record for unit ID id (1 to NXDN_CP_UNIT_MAX): two bytes, little-endian. 0 is no record (removed)
#define NXDN_CP_RADIO_LEN	2u
void nxdn_unit_id_encode(uint16_t id, uint8_t out[NXDN_CP_RADIO_LEN]);
// The radio-wide unit ID as stored: 0 when there is none or it is out of range (the DMR ID or 1 is used: "Same as DMR
// ID" in Settings > My radio)
uint16_t nxdn_radio_unit_id_stored(void);

// What a conventional call is set up from: the channel's block, our unit ID and the talk target
typedef struct {
	nxdn_conv_t conv;
	uint16_t unit_id;
	uint16_t target;	// group or unit
	bool target_unit;	// target is a unit (a private contact)
	uint8_t tx_cipher;	// absent: clear on a system channel
	uint8_t tx_key_id;	// NXDN_KEY_IDS: absent
} nxdn_conv_cfg_t;
// Channel number's set-up from its tag, the radio-wide record and its record ch (read by codeplug_channel); false when
// it isn't a live NXDN channel
bool nxdn_conv_load(uint16_t number, const channel_t *ch, nxdn_conv_cfg_t *out);
// Sets *own_id to the valid system unit ID or zero. Returns whether the system permits transmit.
bool nxdn_system_load(uint8_t system, uint16_t *own_id);
#if CONFIG_NXDN_SCRAMBLER
// Read the matching system key. Zero means missing or invalid.
uint16_t nxdn_system_key(uint8_t system, uint8_t cipher, uint8_t id);
#endif
// Write ch at number as an NXDN channel (channel-modes.md 2.4): the base record in its safe stand-in shape,
// then the tag with conv's block, transmit allowed unless ch->rx_only. A channel that is NXDN already keeps its tag's
// system, fallback, other flags and what its block holds after conv's (codeplug_set_channel_tag), and under a base-own
// tag its record's own mode; else the tag is new.
// Where an NXDN channel is made from the radio's own settings (the VFO, a mode changed for now) or its block edited
CP_CHECK cp_put_t nxdn_conv_save(uint16_t number, const channel_t *ch, const nxdn_conv_t *conv);

#endif
