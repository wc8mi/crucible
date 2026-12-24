// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The order of the keys and PTT (docs/spec/radio-features.md, Keys pressed just before PTT). The input task sends PTT
// straight to the radio task, and the other keys wait in a queue for the UI. A PTT press therefore carries the count
// of the key events queued before it, and the radio core holds it until the UI reports that count as done.
// No RTOS here: what changes a count runs with no other task between (a critical section or a suspended scheduler),
// and the same section holds the queue operation that it counts. key_order_now() may be called from any task.
#ifndef RADIO_KEY_ORDER_H
#define RADIO_KEY_ORDER_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
	uint16_t queued;	// key events put in the UI's queue, PTT's own not among them
	uint8_t lost;		// key events and radio requests that a full queue lost
	bool owed;		// knob steps the UI's queue had no room for yet
} key_order_t;

_Static_assert(sizeof(key_order_t) == sizeof(uint32_t), "read and written as one word");

void key_order_queued(void);
void key_order_lost(void);
void key_order_owed(bool owed);
key_order_t key_order_now(void);

#endif
