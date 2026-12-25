// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Codeplug reads that tell "not there" from "couldn't be read" (codeplug_got.h): the plain reader, with the count of
// failed reads (codeplug_read_faults) taken before it. No lock is held around both: the count only goes up
#include "codeplug/codeplug_got.h"
#include "codeplug/codeplug_tag.h"

static int answer(uint32_t faults, bool ok)
{
	return codeplug_read_faults() != faults ? CODEPLUG_UNREAD : ok ? 0 : CODEPLUG_ABSENT;
}

int codeplug_channel_got(uint16_t number, channel_t *out)
{
	uint32_t faults = codeplug_read_faults();
	(void)codeplug_tag_look(number);	// reads the tags again when that failed: a tagged channel must not pass for a plain one
	return answer(faults, codeplug_channel(number, out));
}

int codeplug_zone_got(uint16_t index, zone_t *out)
{
	uint32_t faults = codeplug_read_faults();
	return answer(faults, codeplug_zone(index, out));
}

int codeplug_contact_got(uint16_t index, contact_t *out)
{
	uint32_t faults = codeplug_read_faults();
	return answer(faults, codeplug_contact(index, out));
}

int codeplug_contact_find_got(uint32_t id, bool group, contact_t *out)
{
	uint32_t faults = codeplug_read_faults();
	uint16_t index = codeplug_contact_find_index(id, group, out);
	int r = answer(faults, index != 0);
	return r < 0 ? r : index;
}

int codeplug_listen_list_got(uint16_t index, listen_list_t *out)
{
	uint32_t faults = codeplug_read_faults();
	return answer(faults, codeplug_listen_list(index, out));
}

int codeplug_zones_got(void)
{
	return !codeplug_zones_known() ? CODEPLUG_UNREAD : codeplug_zones_stored() ? codeplug_zone_count() : 0;
}
