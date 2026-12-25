// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// See codeplug_copy_stub.h
#include "codeplug/codeplug.h"
#include "codeplug_copy_stub.h"
#include "cp_stub.h"

uint16_t sim_tag_copy_from;

cp_got_t codeplug_channel_name(uint16_t number, char out[CODEPLUG_NAME_LEN + 1])
{
	(void)number;
	out[0] = '\0';
	return stub_bool(false);
}

cp_put_t codeplug_set_channel_copy(uint16_t number, const channel_t *ch, uint16_t of)
{
	sim_tag_copy_from = of;
	return codeplug_set_channel(number, ch);
}
