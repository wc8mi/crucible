// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
#ifndef INPUT_FORWARD_H
#define INPUT_FORWARD_H

#include <stdbool.h>
#include "hal_input.h"

// Forward raw edges to the radio; blocking PTT also blocks burst DOWN, but never either UP. ptt_key: the PTT key itself
// is down in this scan, so a merged PTT edge is a press of the user's, not an injected one alone
void input_forward(const input_event_t *ev, bool ptt_blocked, bool ptt_key);

#endif
