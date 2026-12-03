// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A screen text's clip (docs/spec/voice-prompts.md 2): the hash of its English, tr_en(id). An English-only build has
// no key to hash, and a table of key hashes would cost flash in every build, so both name the clip by its English;
// tools/voice_pack.py stores a TR key's clip the same way (clip_hash) and warns where two keys with one English
// translate differently
#ifndef VOICE_TR_H
#define VOICE_TR_H
#include <stdint.h>
#include "ui/i18n.h"
#include "voice/voice_pack.h"

static inline uint32_t voice_tr_hash(tr_id_t id)
{
	return voice_key_hash(tr_en(id));
}
#endif
