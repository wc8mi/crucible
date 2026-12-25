// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "config.h"
#if CONFIG_LAST_HEARD
#include "radio/key_order.h"

// One word, so that a task never reads one count from before a key and another from after it
typedef union {
	key_order_t k;
	uint32_t word;
} order_t;

static volatile uint32_t order;

void key_order_queued(void)
{
	order_t o = { .word = order };
	o.k.queued++;
	order = o.word;
}

void key_order_lost(void)
{
	order_t o = { .word = order };
	o.k.lost++;
	order = o.word;
}

void key_order_owed(bool owed)
{
	order_t o = { .word = order };
	o.k.owed = owed;
	order = o.word;
}

key_order_t key_order_now(void)
{
	return (order_t){ .word = order }.k;
}
#endif
