// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// The codeplug store's channel copy, for tests over a fake codeplug: the channel is stored, and where its tag was to
// come from is noted. Nothing more is copied: the fake store has no tags
#pragma once
#include <stdint.h>

extern uint16_t sim_tag_copy_from;	// the last copy's source (0: none since the test cleared it)
