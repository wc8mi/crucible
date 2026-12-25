// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// NXDN conventional channels in the codeplug (nxdn_codeplug.h, docs/spec/nxdn-codeplug.md)
#include <string.h>
#include "config.h"
#include "nxdn/nxdn_codeplug.h"
#include "nxdn/nxdn.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/codeplug_tag.h"
#include "codeplug/codeplug_records.h"

#if CONFIG_NXDN

void nxdn_conv_decode(const uint8_t *b, int len, nxdn_conv_t *out)
{
	uint8_t f = len >= 1 ? b[0] : 0u;
	uint8_t rx = len >= 2 ? b[1] : 0u;
	uint8_t tx = len >= 3 ? b[2] : 0u;

	out->squelch = (f & 0x03u) == NXDN_SQUELCH_SELECTIVE ? NXDN_SQUELCH_SELECTIVE : NXDN_SQUELCH_RAN;
	out->rate9600 = (f & NXDN_CP_4800) == 0;
	if (rx > NXDN_CP_RAN_MAX)
		rx = 0;			// every RAN
	out->rx_ran = rx;
	// A TX RAN field: its value when set, else the RX RAN (RAN 1 when that is every RAN); bit 6 set is no value
	if ((tx & 0xC0u) == NXDN_CP_TX_RAN_SET)
		out->tx_ran = (uint8_t)(tx & NXDN_CP_RAN_MAX);
	else
		out->tx_ran = rx != 0 ? rx : (uint8_t)NXDN_CP_TX_RAN_DEFAULT;
}

void nxdn_conv_encode(const nxdn_conv_t *c, uint8_t out[NXDN_CP_CONV_LEN])
{
	uint8_t rx = c->rx_ran <= NXDN_CP_RAN_MAX ? c->rx_ran : 0u;
	uint8_t tx_dflt = rx != 0 ? rx : (uint8_t)NXDN_CP_TX_RAN_DEFAULT;

	out[0] = (uint8_t)((c->squelch == NXDN_SQUELCH_SELECTIVE ? NXDN_SQUELCH_SELECTIVE : NXDN_SQUELCH_RAN) |
			   (c->rate9600 ? 0u : NXDN_CP_4800));
	out[1] = rx;
	out[2] = c->tx_ran == tx_dflt ? 0u : (uint8_t)(NXDN_CP_TX_RAN_SET | (c->tx_ran & NXDN_CP_RAN_MAX));
}

static bool unit_ok(uint32_t id)
{
	return id >= 1u && id <= NXDN_CP_UNIT_MAX;
}

uint16_t nxdn_unit_id_decode(const uint8_t *b, int len, uint32_t dmr_id)
{
	uint32_t id = len >= 2 ? (uint32_t)(b[0] | (b[1] << 8)) : 0u;

	if (unit_ok(id))
		return (uint16_t)id;
	return unit_ok(dmr_id) ? (uint16_t)dmr_id : 1u;
}

uint16_t nxdn_radio_unit_id(void)
{
	uint8_t b[8];

	return nxdn_unit_id_decode(b, unread_as_no_length(codeplug_mode_settings(CODEPLUG_KIND_NXDN, b, sizeof b)),
				   (uint32_t)unread_as_none(codeplug_dmr_id()));
}

void nxdn_unit_id_encode(uint16_t id, uint8_t out[NXDN_CP_RADIO_LEN])
{
	out[0] = (uint8_t)id;
	out[1] = (uint8_t)(id >> 8);
}

uint16_t nxdn_radio_unit_id_stored(void)
{
	uint8_t b[8];
	int len = unread_as_no_length(codeplug_mode_settings(CODEPLUG_KIND_NXDN, b, sizeof b));
	uint32_t id = len >= 2 ? (uint32_t)(b[0] | (b[1] << 8)) : 0u;

	return unit_ok(id) ? (uint16_t)id : 0u;
}

// Our unit ID: the channel's (the record's own ID), else the radio's (nxdn_radio_unit_id)
static uint16_t unit_id(const channel_t *ch)
{
	return unit_ok(ch->dmr_id) ? (uint16_t)ch->dmr_id : nxdn_radio_unit_id();
}

// The talk target from the record's contact (2, nxdn_cp_contact_target): a group, a unit, all call; an ID out of range
// = group 1. A blank contact takes the RX group list's first group, since a qdmr codeplug writes one or the other
// (codeplug_talk.c). Neither is a RAN-only call: a group call to the Null Group ID, the RAN alone choosing who hears it (NXDN TS 1-B
// 8.1.1.1)
static void talk_target(const channel_t *ch, uint16_t *target, bool *unit)
{
	contact_t c;
#if CONFIG_DMR
	// the contact, else the RX group list's first group
	uint16_t idx = (uint16_t)unread_as_none(codeplug_channel_talk_contact(ch));
#else
	uint16_t idx = ch->contact;
#endif

	*unit = false;
	if (idx == 0u || !unread_as_absent(codeplug_contact(idx, &c))) {
		*target = NXDN_CP_GROUP_NULL;
		return;
	}
	nxdn_cp_contact_target(&c, target, unit);
}

bool nxdn_conv_load(uint16_t number, const channel_t *ch, nxdn_conv_cfg_t *out)
{
	uint8_t b[NXDN_CP_CONV_LEN + 8u + CODEPLUG_TAG_HEAD_MAX];
	const int cap = (int)(sizeof b - CODEPLUG_TAG_HEAD_MAX);
	int len;

	if (ch->kind != CODEPLUG_KIND_NXDN)
		return false;
	len = unread_as_no_length(codeplug_tag_params(number, ch, b, (uint16_t)cap));
	if (len < 0)
		return false;
	nxdn_conv_decode(b, len < cap ? len : cap, &out->conv);
	out->tx_cipher = len >= 4 ? b[3] : NXDN_CIPHER_NONE;
	out->tx_key_id = len >= 5 ? b[4] : NXDN_KEY_IDS;
	out->unit_id = unit_id(ch);
	talk_target(ch, &out->target, &out->target_unit);
	return true;
}

bool nxdn_system_load(uint8_t system, uint16_t *own_id)
{
	codeplug_system_t s;
	uint8_t header[CODEPLUG_SYS_HDR];

	*own_id = 0;
	if (!unread_as_absent(codeplug_system(system, &s, header, 0)) || s.type != CODEPLUG_SYSTYPE_NXDN)
		return false;
	if (unit_ok(s.own_id))
		*own_id = (uint16_t)s.own_id;
	return (s.flags & CODEPLUG_SYS_TX) != 0;
}

#if CONFIG_NXDN_SCRAMBLER
uint16_t nxdn_system_key(uint8_t system, uint8_t cipher, uint8_t id)
{
	codeplug_system_t s;
	uint8_t header[CODEPLUG_SYS_HDR], key[2];

	if (cipher != NXDN_CIPHER_SCRAMBLE || id >= NXDN_KEY_IDS ||
	    !unread_as_absent(codeplug_system(system, &s, header, 0)) || s.type != CODEPLUG_SYSTYPE_NXDN ||
	    unread_as_no_length(codeplug_traffic_key(system, cipher, id, key, sizeof key)) != (int)sizeof key)
		return 0;
	uint16_t seed = (uint16_t)(key[0] | (key[1] << 8));
	return seed <= NXDN_SCRAMBLE_KEY_MAX ? seed : 0;
}
#endif

cp_put_t nxdn_conv_save(uint16_t number, const channel_t *ch, const nxdn_conv_t *conv)
{
	channel_t c = *ch;
	uint8_t blk[NXDN_CP_CONV_LEN];
	// A channel of the kind already keeps the system it names
	uint8_t system = ch->kind == CODEPLUG_KIND_NXDN ? ch->system : CODEPLUG_SYSTEM_NONE;
	codeplug_tag_t t = { .kind = CODEPLUG_KIND_NXDN, .system = system, .flags = ch->rx_only ? 0u : CODEPLUG_TAG_TX };

	// The safe stand-in: DMR, receive only (the tag carries transmit allowed). Under a tag that says the base record
	// is a channel of its own, codeplug_set_channel keeps that channel's mode instead
	c.kind = CODEPLUG_KIND_NXDN;
	c.system = system;
	c.mode = RADIO_MODE_DMR;
	c.rx_only = true;
	nxdn_conv_encode(conv, blk);
	// A tag of the kind that followed the record keeps its fallback, its other flags and what it stores after this
	// block (an editor's or a later firmware's); else a new one
	return codeplug_set_channel_tag(number, &c, &t, blk, sizeof blk);
}

#endif	// CONFIG_NXDN
