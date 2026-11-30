// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 FM transmit sub-audio from the HR_C6000's own generator (hardware-md9600.md 19.9). The PWM on PC7
// (subtone_md9600.c) moves the reference oscillator and with it the carrier, so CTCSS and DCS come from the chip by
// default and PC7 stays released. PWM stays as the fallback (a CTCSS value the chip's table lacks, a chip that didn't
// answer) and as the debug link's A/B choice (RADIO op 47, hal_radio_t.tx_subtone_src).
//
// The plan and the register writes are pure, so the host tests run them on a fake chip
// (boards/md9600/tests/md9600SubtoneTest.c); c6000_md9600.c applies them to the board's chip.
#ifndef SUBTONE_CHIP_MD9600_H
#define SUBTONE_CHIP_MD9600_H

#include <stdbool.h>
#include <stdint.h>
#include "hal_radio.h"
#include "modem/hrc6000/hrc6000.h"

// The debug link's choice (RADIO op 47), RAM only, from the next key-up
enum { MD9600_TONE_SRC_DEFAULT = 0, MD9600_TONE_SRC_CHIP = 1, MD9600_TONE_SRC_PWM = 2 };
#define MD9600_TONE_FLIP_DCS	0x01u	// flags: the other sense of 4:0xA2 bit 3 (the manual's)
#define MD9600_TONE_FLAGS	0x01u	// every flag the board knows
typedef struct {
	uint8_t source;		// MD9600_TONE_SRC_*
	uint8_t level;		// 4:0xA0 for the steady tone; 0 = the band's
	uint8_t flags;		// MD9600_TONE_FLIP_DCS
} md9600_tone_override_t;

// Which generator sends one transmission's sub-audio
typedef enum { MD9600_TONE_OFF, MD9600_TONE_CHIP, MD9600_TONE_PWM } md9600_tone_path_t;

// The 134.4 Hz DCS turn-off tail, from the chip's single-tone generator: 134 Hz there (its step is 2.048 per Hz)
#define MD9600_TONE_TAIL_HZ	134u

typedef struct {
	md9600_tone_path_t path;
	hrc6000_tone_t kind;	// HRC6000_TONE_CTCSS or _DCS on the chip path
	uint16_t value;		// subtone_t.value: Hz x 10, or the DCS code's octal digits as a 9-bit number
	bool invert;		// hrc6000_tx_subtone's DCS polarity, after the flip flag
	uint8_t dev;		// 4:0xA0 for the steady tone
	uint8_t tail_dev;	// 4:0xA0 for the DCS tail (2-tone mode, another scale); 0 for CTCSS
} md9600_tone_plan_t;

// The plan for tone (NULL or TONE_NONE: off) on a band and bandwidth. o NULL: the board's defaults
void md9600_tone_plan(const subtone_t *tone, bool uhf, bool wide, const md9600_tone_override_t *o,
		      md9600_tone_plan_t *p);
// The chip path's register writes during FM TX; false off the chip path or on a bus error
bool md9600_tone_chip_start(hrc_t *dev, const md9600_tone_plan_t *p);
// The DCS tail on the chip path (hal_radio_t.tx_tail): on, the DCS off and 134 Hz from the single-tone generator
// (sig is the board's, shared with the 1750 Hz burst and the roger beep); off, the tone off. False without a tail
bool md9600_tone_chip_tail(hrc_t *dev, hrc6000_tx_sig_t *sig, const md9600_tone_plan_t *p, bool on);

// c6000_md9600.c, with CONFIG_SUBTONE and CONFIG_MD9600_TX. After md9600_c6000_fm_tx: the transmission's sub-audio on
// the chip, else the path the caller must take (MD9600_TONE_PWM: start subtone_md9600.c's PWM)
md9600_tone_path_t md9600_c6000_tx_subtone(const subtone_t *tone);
bool md9600_c6000_tx_subtone_tail(bool on);
// The debug link's choice (hal_radio_t.tx_subtone_src); false for a source or flag the board doesn't know
bool md9600_c6000_tone_override(uint8_t source, uint8_t level, uint8_t flags);
// For the view: the choice and the last transmission's plan
void md9600_c6000_tone_diag(md9600_tone_override_t *o, md9600_tone_plan_t *p);

#endif
