// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A stored channel copied with its mode tag (codeplug_tag.h), for the channel editor's Save as new
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_tag.h"
#include "storage/storage.h"

int codeplug_channel_copy(uint16_t from, uint16_t to, const channel_t *ch)
{
	char name[CODEPLUG_NAME_LEN + 1];
	storage_lock();
	uint32_t faults = codeplug_read_faults();
	bool there = codeplug_channel_name(to, name);
	int r = CODEPLUG_UNREAD;
	if (codeplug_tag_look(from) != CODEPLUG_UNREAD && codeplug_read_faults() == faults) {
		bool written = codeplug_set_channel(to, ch);
		if (written && codeplug_tag_copy(from, to, ch)) {
			r = 0;
		} else if (codeplug_read_faults() == faults) {
			r = CODEPLUG_ABSENT;
		} else if (written && !there) {
			(void)codeplug_delete_channel(to);
		}
	}
	storage_unlock();
	return r;
}
