// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 FM transmit sub-audio from the HR_C6000 (subtone_chip_md9600.h; hardware-md9600.md 19.9). No measured tone
// deviation on this board yet: the levels are the shared HR_C6000 table's (modem-hrc6000.md 8), the stock firmware's
// own levels being for PC7 PWM, and the debug link trims them (RADIO op 47).
#include <stddef.h>
#include "subtone_chip_md9600.h"

// The DCS tail from the 2-tone generator, whose 0xA0 scale is the DTMF column's (about 1.8 kHz): 5/24 of it is about
// 375 Hz, the steady tone's target
#define TAIL_NUM	5u
#define TAIL_DEN	24u

void md9600_tone_plan(const subtone_t *tone, bool uhf, bool wide, const md9600_tone_override_t *o,
		      md9600_tone_plan_t *p)
{
	*p = (md9600_tone_plan_t){ .path = MD9600_TONE_OFF, .kind = HRC6000_TONE_NONE };
	if (tone == NULL || tone->type == TONE_NONE) {
		return;
	}
	p->value = tone->value;
	uint8_t source = o != NULL ? o->source : MD9600_TONE_SRC_DEFAULT;
	if (source == MD9600_TONE_SRC_PWM || (tone->type == TONE_CTCSS && hrc6000_ctcss_index(tone->value) == 0)) {
		p->path = MD9600_TONE_PWM;
		return;
	}
	hrc6000_fm_dev_t d = hrc6000_fm_deviation(uhf, wide);
	p->path = MD9600_TONE_CHIP;
	if (tone->type == TONE_CTCSS) {
		p->kind = HRC6000_TONE_CTCSS;
		p->dev = d.ctcss;
	} else {
		p->kind = HRC6000_TONE_DCS;
		p->dev = d.dcs;
		p->invert = (tone->type == TONE_DCS_INV) != (o != NULL && (o->flags & MD9600_TONE_FLIP_DCS) != 0);
		uint32_t t = ((uint32_t)d.dtmf * TAIL_NUM + TAIL_DEN / 2u) / TAIL_DEN;
		p->tail_dev = (uint8_t)(t != 0 ? t : 1u);
	}
	if (o != NULL && o->level != 0) {
		p->dev = o->level;
	}
}

bool md9600_tone_chip_start(hrc_t *dev, const md9600_tone_plan_t *p)
{
	return p->path == MD9600_TONE_CHIP && hrc6000_tx_subtone(dev, p->kind, p->value, p->invert, p->dev);
}

bool md9600_tone_chip_tail(hrc_t *dev, hrc6000_tx_sig_t *sig, const md9600_tone_plan_t *p, bool on)
{
	if (p->path != MD9600_TONE_CHIP || p->kind != HRC6000_TONE_DCS) {
		return false;
	}
	if (!on) {
		return hrc6000_tx_pair(dev, sig, 0, 0, 0);
	}
	// A roger beep still sounding gives its registers back first, so the ones saved for the tail have the DCS off
	bool ok = hrc6000_tx_pair(dev, sig, 0, 0, 0);
	ok &= hrc6000_tx_subtone(dev, HRC6000_TONE_NONE, 0, false, 0);
	return ok && hrc6000_tx_pair(dev, sig, MD9600_TONE_TAIL_HZ, MD9600_TONE_TAIL_HZ, p->tail_dev);
}
