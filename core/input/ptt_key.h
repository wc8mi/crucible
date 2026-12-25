// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// What a key scan says of the physical PTT key, for the radio core (radio_sm_key_scan): the radio's own key and a wired
// hand mic, told apart from an injected PTT, which the input engine ORs into the same key
#ifndef PTT_KEY_H
#define PTT_KEY_H

#include <stdbool.h>
#include <stdint.h>
#include "radio/radio_sm.h"

#if RFOUNDRY_TONE_HOLD
typedef struct {
	bool shared;	// an injected PTT is held, or was since PTT was last up
} ptt_key_t;

// Before the scan's edges go out. raw: the key as scanned; injected: an injected PTT; held: PTT as last reported
// (debounced, both sources); line_unsure: hal_input_t.ptt_unsure. Returns RADIO_KEY_*
static inline uint8_t ptt_key_scan(ptt_key_t *s, bool raw, bool injected, bool held, bool line_unsure)
{
	s->shared = injected || (held && s->shared);
	bool unsure = line_unsure || (held && !raw);	// the release's debounce: the key is up, its edge not out yet
	return (uint8_t)((s->shared ? RADIO_KEY_SHARED : 0u) | (unsure ? RADIO_KEY_UNSURE : 0u));
}
#endif

#endif
