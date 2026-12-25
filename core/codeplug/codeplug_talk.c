// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// A channel's default talk target (codeplug.h, docs/spec/dmr-voice.md 2). Only codeplug_contact() and
// codeplug_listen_list() underneath, so the host tests' codeplug fakes serve it too
#include "config.h"
#include "codeplug/codeplug.h"

#if CONFIG_DMR

cp_got_t codeplug_channel_talk_contact(const channel_t *ch)
{
	if (ch->contact != 0) {
		return cp_got(ch->contact);
	}
	// No TX contact: the first talkgroup of the RX group list. qdmr's open-firmware encoder writes a channel's TX
	// contact or its group list, never both
	listen_list_t list;		// on the stack: the radio and UI tasks both call this
	contact_t c;
	cp_got_t g = ch->listen_list != 0 ? codeplug_listen_list(ch->listen_list, &list) : cp_not_there();
	for (uint8_t i = 0; cp_good(g) && i < list.count; i++) {
		cp_got_t one = codeplug_contact(list.contacts[i], &c);
		if (cp_good(one) && c.type != CONTACT_PRIVATE) {
			return cp_got(list.contacts[i]);
		}
		if (cp_is_unread(one)) {
			return one;	// it may be the first talkgroup: a later one is not the answer
		}
	}
	return cp_is_unread(g) ? g : cp_not_there();
}

#endif
