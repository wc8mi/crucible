// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "config.h"
#if CONFIG_LAST_HEARD
#include <string.h>
#include "radio/radio_override.h"

static radio_override_t now;
static bool vfo_b;

void radio_override_set(const radio_override_t *o)
{
	if (o == NULL) {
		memset(&now, 0, sizeof now);	// RADIO_OVERRIDE_NONE, and nothing left of the last one
	} else {
		now = *o;
	}
}

void radio_override_vfo(bool b)
{
	vfo_b = b;
}

const radio_override_t *radio_override(void)
{
	return &now;
}

const radio_override_t *radio_override_for(const channel_t *ch, uint16_t number)
{
	return now.owner != RADIO_OVERRIDE_NONE && now.number == number && now.rx_hz == ch->rx_hz &&
	       now.tx_hz == ch->tx_hz && now.mode == ch->mode && (number != 0 || now.vfo_b == vfo_b) ? &now : NULL;
}

bool radio_override_same(const radio_override_t *a, const radio_override_t *b)
{
	return a->rx_hz == b->rx_hz && a->tx_hz == b->tx_hz && a->dst == b->dst && a->number == b->number &&
	       a->tx_code == b->tx_code && a->rx_code == b->rx_code && a->mode == b->mode && a->ts == b->ts &&
	       a->priv == b->priv && a->vfo_b == b->vfo_b && strcmp(a->to, b->to) == 0;
}

bool radio_override_codes(radio_override_t *o, uint16_t heard, uint16_t rx, uint16_t tx, bool any)
{
	o->rx_code = rx;
	o->tx_code = tx;
	if (any) {
		o->tx_code = heard;
	} else if (heard != rx) {
		if (rx != tx) {
			return false;
		}
		o->rx_code = o->tx_code = heard;
	}
	return true;
}
#endif
