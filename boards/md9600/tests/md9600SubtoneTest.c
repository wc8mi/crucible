// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// MD-9600 FM transmit sub-audio from the HR_C6000 (subtone_chip_md9600.c, hrc6000_tx_subtone; hardware-md9600.md
// 19.9): the chip's CTCSS index table, the plan per band, bandwidth and tone kind (the chip by default, PWM on PC7
// only for a CTCSS value the chip lacks or when the debug link asks), the deviation and polarity overrides, the
// register writes, and the DCS turn-off tail from the single-tone generator. Against a fake register file
#include <stdio.h>
#include <string.h>
#include "subtone_chip_md9600.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	failures++; } } while (0)

static uint8_t regs[8][256];
static uint8_t ext[8][0x800];
static int writes;

static bool fake_transfer(void *ctx, const uint8_t *hdr, uint8_t hdr_len, const uint8_t *tx, uint8_t *rx, uint16_t len)
{
	(void)ctx;
	uint8_t page = hdr[0] & 7u;
	bool read = (hdr[0] & 0x80u) != 0;
	if (hdr_len == 3) {
		uint16_t a = (uint16_t)(hdr[1] | ((uint16_t)hdr[2] << 8));
		for (uint16_t i = 0; i < len; i++) {
			if (read) {
				rx[i] = ext[page][(a + i) & 0x7FFu];
			} else {
				ext[page][(a + i) & 0x7FFu] = tx[i];
			}
		}
		return true;
	}
	for (uint16_t i = 0; i < len; i++) {
		uint8_t r = (uint8_t)(hdr[1] + i);
		if (read) {
			if (rx != NULL) {
				rx[i] = regs[page][r];
			}
		} else {
			regs[page][r] = tx != NULL ? tx[i] : 0xFFu;
			writes++;
		}
	}
	return true;
}

static void no_delay(uint32_t v) { (void)v; }

static const hrc_bus_t bus = { fake_transfer, no_delay, no_delay, NULL, NULL };
static hrc_t dev;

static md9600_tone_plan_t plan(uint8_t type, uint16_t value, bool uhf, bool wide, const md9600_tone_override_t *o)
{
	subtone_t t = { .type = type, .value = value };
	md9600_tone_plan_t p;
	md9600_tone_plan(&t, uhf, wide, o, &p);
	return p;
}

// FM TX as hrc6000_set_mode_fm_tx leaves it: no tone mode, the mic on
static void fm_tx_regs(void)
{
	memset(regs, 0, sizeof regs);
	regs[4][0xE0] = 0xC9;
	regs[4][0xA0] = 0x55;	// whatever the mode set-up wrote: the plan's value must replace it
	regs[4][0xA2] = 0xFF;
	writes = 0;
}

int main(void)
{
	hrc6000_attach(&dev, &bus);

	// The chip's table (hrc6000-registers.md 7.4): out of order past 38
	CHECK(hrc6000_ctcss_index(670) == 1);
	CHECK(hrc6000_ctcss_index(1000) == 12);
	CHECK(hrc6000_ctcss_index(2503) == 38);
	CHECK(hrc6000_ctcss_index(693) == 39);
	CHECK(hrc6000_ctcss_index(625) == 40);
	CHECK(hrc6000_ctcss_index(2541) == 51);
	CHECK(hrc6000_ctcss_index(1234) == 0);
	CHECK(hrc6000_ctcss_index(0) == 0);

	// Off
	md9600_tone_plan_t p;
	md9600_tone_plan(NULL, true, false, NULL, &p);
	CHECK(p.path == MD9600_TONE_OFF);
	p = plan(TONE_NONE, 0, true, false, NULL);
	CHECK(p.path == MD9600_TONE_OFF);

	// CTCSS from the chip by default, at the shared table's level per band and bandwidth; no tail
	p = plan(TONE_CTCSS, 1000, true, false, NULL);
	CHECK(p.path == MD9600_TONE_CHIP && p.kind == HRC6000_TONE_CTCSS && p.value == 1000);
	CHECK(p.dev == 0x06 && p.tail_dev == 0);
	CHECK(plan(TONE_CTCSS, 1000, true, true, NULL).dev == 0x09);
	CHECK(plan(TONE_CTCSS, 1000, false, false, NULL).dev == 0x10);
	CHECK(plan(TONE_CTCSS, 1000, false, true, NULL).dev == 0x18);
	// A value the chip lacks goes to PWM; every core tone is in the table
	CHECK(plan(TONE_CTCSS, 1234, true, false, NULL).path == MD9600_TONE_PWM);

	// DCS: level, polarity and the tail's level from the DTMF column (5/24, rounded)
	p = plan(TONE_DCS, 19, true, false, NULL);
	CHECK(p.path == MD9600_TONE_CHIP && p.kind == HRC6000_TONE_DCS && p.value == 19);
	CHECK(p.dev == 0x01 && !p.invert && p.tail_dev == 4);
	p = plan(TONE_DCS, 19, false, true, NULL);
	CHECK(p.dev == 0x06 && p.tail_dev == 24);
	CHECK(plan(TONE_DCS_INV, 19, true, false, NULL).invert);

	// The debug link's choices
	md9600_tone_override_t o = { .source = MD9600_TONE_SRC_PWM };
	CHECK(plan(TONE_CTCSS, 1000, true, false, &o).path == MD9600_TONE_PWM);
	CHECK(plan(TONE_DCS, 19, true, false, &o).path == MD9600_TONE_PWM);
	o = (md9600_tone_override_t){ .source = MD9600_TONE_SRC_CHIP, .level = 0x20 };
	p = plan(TONE_CTCSS, 1000, true, false, &o);
	CHECK(p.path == MD9600_TONE_CHIP && p.dev == 0x20);
	o = (md9600_tone_override_t){ .flags = MD9600_TONE_FLIP_DCS };
	CHECK(plan(TONE_DCS, 19, true, false, &o).invert);
	CHECK(!plan(TONE_DCS_INV, 19, true, false, &o).invert);
	CHECK(plan(TONE_CTCSS, 1000, true, false, &o).dev == 0x06);	// the flag leaves CTCSS alone

	// The register writes: CTCSS 100.0 (index 12), no reverse burst, the mode last
	fm_tx_regs();
	p = plan(TONE_CTCSS, 1000, true, false, NULL);
	CHECK(md9600_tone_chip_start(&dev, &p));
	CHECK(regs[4][0xA1] == 0x08 && regs[4][0xA8] == 12 && regs[4][0xA0] == 0x06 && regs[4][0xA2] == 0x00);

	// DCS 023 normal (bit 3 set, as traced), 754 inverted (code 0x1EC: bit 8 in 0xAC)
	fm_tx_regs();
	p = plan(TONE_DCS, 023, true, false, NULL);
	CHECK(md9600_tone_chip_start(&dev, &p));
	CHECK(regs[4][0xA1] == 0x04 && regs[4][0xAB] == 19 && regs[4][0xAC] == 0 && regs[4][0xA2] == 0x08);
	CHECK(regs[4][0xA0] == 0x01);
	fm_tx_regs();
	p = plan(TONE_DCS_INV, 0754, false, false, NULL);
	CHECK(md9600_tone_chip_start(&dev, &p));
	CHECK(regs[4][0xAB] == 0xEC && regs[4][0xAC] == 1 && regs[4][0xA2] == 0x00 && regs[4][0xA0] == 0x04);

	// The PWM path writes nothing to the chip; a tone the chip lacks is refused by the driver too
	fm_tx_regs();
	p = plan(TONE_CTCSS, 1000, true, false, &(md9600_tone_override_t){ .source = MD9600_TONE_SRC_PWM });
	CHECK(!md9600_tone_chip_start(&dev, &p) && writes == 0);
	CHECK(!hrc6000_tx_subtone(&dev, HRC6000_TONE_CTCSS, 1234, false, 6) && writes == 0);

	// The DCS tail: the DCS off, 134 Hz from the 2-tone generator at the tail's level, the mic off; then everything back
	fm_tx_regs();
	hrc6000_tx_sig_t sig = { 0 };
	p = plan(TONE_DCS, 023, true, false, NULL);
	CHECK(md9600_tone_chip_start(&dev, &p));
	CHECK(md9600_tone_chip_tail(&dev, &sig, &p, true));
	CHECK(sig.on && (regs[4][0xA1] & 0x7Fu) == 0x10 && regs[4][0xA0] == 4);
	uint16_t step = hrc6000_tone_step(MD9600_TONE_TAIL_HZ);
	CHECK((uint16_t)(ext[1][0x11A] | (ext[1][0x11B] << 8)) == step);
	CHECK(regs[4][0xE0] == (0xC9u & ~0x66u));	// the microphone inputs off (LINEIN1, LINEIN2, MIC_N, MIC_P)
	CHECK(md9600_tone_chip_tail(&dev, &sig, &p, false));
	CHECK(!sig.on && regs[4][0xA1] == 0x00 && regs[4][0xA0] == 0x01 && regs[4][0xE0] == 0xC9);

	// A roger beep still on when the tail starts: its registers come back before the tail saves them
	fm_tx_regs();
	sig = (hrc6000_tx_sig_t){ 0 };
	CHECK(md9600_tone_chip_start(&dev, &p));
	CHECK(hrc6000_tx_pair(&dev, &sig, 1000, 1000, 0x12));	// saves 0xA1 = 0x04 (the DCS)
	CHECK(md9600_tone_chip_tail(&dev, &sig, &p, true));
	CHECK(md9600_tone_chip_tail(&dev, &sig, &p, false));
	CHECK(regs[4][0xA1] == 0x00);	// not the DCS again before the carrier drops

	// No tail for CTCSS or off the chip path
	p = plan(TONE_CTCSS, 1000, true, false, NULL);
	CHECK(!md9600_tone_chip_tail(&dev, &sig, &p, true));
	p = plan(TONE_DCS, 023, true, false, &(md9600_tone_override_t){ .source = MD9600_TONE_SRC_PWM });
	CHECK(!md9600_tone_chip_tail(&dev, &sig, &p, true));

	// Off turns the generator off
	regs[4][0xA1] = 0x08;
	CHECK(hrc6000_tx_subtone(&dev, HRC6000_TONE_NONE, 0, false, 0) && regs[4][0xA1] == 0x00);

	printf("md9600SubtoneTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
