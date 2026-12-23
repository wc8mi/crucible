// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "config.h"
#if CONFIG_LAST_HEARD
#include "radio/key_order.h"

static volatile uint16_t queued;
static volatile uint8_t lost;
static volatile bool owes;

void key_order_queued(void)
{
	queued = (uint16_t)(queued + 1u);
}

void key_order_lost(void)
{
	lost = (uint8_t)(lost + 1u);
}

void key_order_owed(bool owed)
{
	owes = owed;
}

key_order_t key_order_now(void)
{
	return (key_order_t){ .queued = queued, .lost = lost, .owed = owes };
}
#endif
