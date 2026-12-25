// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Codeplug reads for code that writes (docs/spec/codeplug-settings.md 4.1). The plain readers answer "not there" for a
// flash read that failed too, which is right for a screen or the receiver and wrong for an edit: a channel taken for
// missing gets its number reused, a zone taken for missing is added a second time. These answer the three apart, in
// one register: 0 or more, CODEPLUG_ABSENT, or CODEPLUG_UNREAD, on which an edit changes nothing and fails.
// *out is valid only with 0 or more. Another task's failed read during the call can turn an answer into
// CODEPLUG_UNREAD, never the other way
#ifndef CODEPLUG_GOT_H
#define CODEPLUG_GOT_H

#include "codeplug/codeplug.h"

int codeplug_channel_got(uint16_t number, channel_t *out);
int codeplug_zone_got(uint16_t index, zone_t *out);
int codeplug_contact_got(uint16_t index, contact_t *out);
// The contact's index (from 1)
int codeplug_contact_find_got(uint32_t id, bool group, contact_t *out);
int codeplug_listen_list_got(uint16_t index, listen_list_t *out);
// How many zones are stored
int codeplug_zones_got(void);

#endif
