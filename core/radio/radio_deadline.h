// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The radio task's periodic deadlines (radio_task.c): the next one is a period after the one just served, unless the
// work ran past it. Then it is a period after the work finished, so a run of slow polls (a scan's retunes) still
// leaves a whole period for the lower priority tasks instead of polling back to back. Pure, for the host tests.
#ifndef RFOUNDRY_RADIO_DEADLINE_H
#define RFOUNDRY_RADIO_DEADLINE_H

#include <stdint.h>

// due: the deadline just served; done: the tick count after the work. Tick counts wrap: compared as differences
static inline uint32_t radio_deadline_next(uint32_t due, uint32_t period, uint32_t done)
{
	uint32_t next = due + period;
	return (int32_t)(done - next) >= 0 ? done + period : next;
}

#endif
