// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// See codeplug_reads_sim.h
#include "codeplug/codeplug.h"
#include "codeplug_reads_sim.h"

bool sim_codeplug_unread;
static uint32_t faults;

uint32_t codeplug_read_faults(void)
{
	return sim_codeplug_unread ? ++faults : faults;	// one more at each look: every answer in between is short of something
}

void codeplug_read_failed(void) { faults++; }
bool codeplug_refresh(void) { return true; }
bool codeplug_zones_known(void) { return !sim_codeplug_unread; }
