// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The physical PTT key on a line that hears the radio's own speaker (BOARD_PTT_SOUND, docs/spec/gotchas.md 16.2), told
// to the radio core after each key scan. What that line hides or finds out is about the physical key alone: while an
// injected key holds PTT too, neither a release found there nor an unsure reading ends or delays the press. Pure
#ifndef INPUT_PTT_SOUND_H
#define INPUT_PTT_SOUND_H

#include "hal_input.h"
#include "radio/radio_sm.h"

// releases: hal_input_t.ptt_releases at the last scan, the caller's to keep
static inline void ptt_sound_step(uint8_t *releases, bool injected, const hal_input_t *in)
{
	uint8_t n = in->ptt_releases != NULL ? in->ptt_releases() : 0;
	bool released = n != *releases;
	*releases = n;
	radio_sm_ptt_key(released && !injected, !injected && in->ptt_unsure != NULL && in->ptt_unsure());
}

#endif
