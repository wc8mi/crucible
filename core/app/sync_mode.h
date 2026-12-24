// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// Sync mode (prototype, design 195 version 5): the start in which a program writes the codeplug, or the radio asks
// because it cannot tell which codeplug is current. The radio core, hotspot and network never start in it
#ifndef RFOUNDRY_SYNC_MODE_H
#define RFOUNDRY_SYNC_MODE_H

#include <stdbool.h>
#include "config.h"

#if CONFIG_CODEPLUG_SYNC
// This start was asked for by a program: true from the first instruction, so a board can leave its radio parts off
bool sync_mode_start(void);
// Once the codeplug's record is read: whether this start is a sync mode one
bool sync_mode_enter(void);
bool sync_mode(void);
bool sync_mode_asks(void);	// the start is one because the radio cannot tell, not for a program
void sync_mode_run(void);	// the start task: screen, keys and power until the restart. Does not return
#else
static inline bool sync_mode_start(void) { return false; }
static inline bool sync_mode(void) { return false; }
#endif
#endif
