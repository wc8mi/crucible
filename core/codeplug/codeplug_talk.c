// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// What a press talks to: the channel itself (its id) and its default talk target (codeplug.h, docs/spec/dmr-voice.md
// 2). Only codeplug_contact() and codeplug_listen_list() underneath, so the host tests' codeplug fakes serve it too
#include "config.h"
#include "codeplug/codeplug.h"

static uint32_t mix(uint32_t h, uint32_t v)
{
	for (uint8_t i = 0; i < 4; i++) {
		h = (h ^ (uint8_t)(v >> (8u * i))) * 16777619u;
	}
	return h;
}

uint32_t codeplug_channel_id(const channel_t *ch)
{
	uint32_t h = 2166136261u;
	for (uint8_t i = 0; i < CODEPLUG_NAME_LEN && ch->name[i] != '\0'; i++) {
		h = (h ^ (uint8_t)ch->name[i]) * 16777619u;
	}
	h = mix(mix(h, ch->rx_hz), ch->tx_hz);
	// The kind decides the mode, and the radio core writes that mode into the record it runs
	h = mix(h, ch->kind != 0 ? 0x100u | ch->kind : ch->mode);
	return h != 0 ? h : 1u;
}

uint32_t codeplug_vfo_id(uint32_t rx_hz, uint32_t tx_hz, uint8_t mode)
{
	uint32_t h = mix(mix(mix(2166136261u, rx_hz), tx_hz), mode);
	return h != 0 ? h : 1u;
}

#if CONFIG_DMR

uint16_t codeplug_channel_talk_contact(const channel_t *ch)
{
	if (ch->contact != 0) {
		return ch->contact;
	}
	// No TX contact: the first talkgroup of the RX group list. qdmr's open-firmware encoder writes a channel's TX
	// contact or its group list, never both
	listen_list_t list;		// on the stack: the radio and UI tasks both call this
	contact_t c;
	if (ch->listen_list != 0 && codeplug_listen_list(ch->listen_list, &list)) {
		for (uint8_t i = 0; i < list.count; i++) {
			if (codeplug_contact(list.contacts[i], &c) && c.type != CONTACT_PRIVATE) {
				return list.contacts[i];
			}
		}
	}
	return 0;
}

#endif
