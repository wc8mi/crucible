// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include "fuzz.h"
#include "input/quadrature/quadrature.h"
#include "../pins.h"

static uint32_t mux, ddr[3], levels[3], outs[3], ins[3];
#define IO_DIPLEX1 mux
#define GPIOA_BASE 0
#define GPIOB_BASE 1
#define GPIOC_BASE 2
#define GPIO_DDR 0
#define REG32(a) ddr[a]
static void hrc_pin_out(uint8_t pin, bool on)
{
	uint32_t bit = 1u << (pin % 32);
	outs[pin / 32] |= bit;
	ddr[pin / 32] |= bit;
	levels[pin / 32] = (levels[pin / 32] & ~bit) | (on ? bit : 0);
}
static void hrc_pin_in(uint8_t pin)
{
	ins[pin / 32] |= 1u << (pin % 32);
	ddr[pin / 32] &= ~(1u << (pin % 32));
}
#include BOARD_IO_HEADER
#include BOARD_VOLUME_HEADER

int main(void)
{
	fuzz_t f;
	fuzz_init(&f, 0x3621);
	for (long n = 0; n < fuzz_iters(1000); n++) {
		mux = fuzz_next(&f);
		for (unsigned i = 0; i < 3; i++) {
			ddr[i] = fuzz_next(&f);
			levels[i] = fuzz_next(&f);
			outs[i] = ins[i] = 0;
		}
		// Shared initialization drives both low before the board applies its final directions.
		hrc_pin_out(PIN_BT_ENABLE, false);
		hrc_pin_out(PIN_KEY_BACKLIGHT, false);
		uint32_t held_low = outs[1];
		board_io_init();
		assert((ddr[1] & held_low) == held_low && (levels[1] & held_low) == 0);
		assert(mux == 0xFFEFFE07u);
		assert(ddr[0] == 0x270604E0u && ddr[1] == 0x23A1D11Fu && ddr[2] == 0x00047FC4u);
		assert(outs[0] == 0x26000000u && outs[1] == (0x23000000u | held_low) && outs[2] == 0x40000u);
		assert((levels[0] & outs[0]) == 0x20000000u);
		assert((levels[1] & outs[1]) == 0x22000000u);
		assert((levels[2] & outs[2]) == 0);
		assert(ins[0] == 0 && ins[1] == 0x00400220u && ins[2] == 0);
	}
	assert(board_volume_fm(0, false) == board_volume_fm(1, false));	// the amplifier gate mutes step 0
	// FM: the DAC at 1 and the fine gain (bits 9:4) from BOARD_VOLUME_FM_LOW at step 1 to BOARD_VOLUME_FM_TOP at the top,
	// rising every step
	assert(RADIO_VOLUME_MAX == 32 && BOARD_VOLUME_FM_TOP <= 63u);
	assert(board_volume_fm(1, false) == (0xB001u | BOARD_VOLUME_FM_LOW << 4));
	assert(board_volume_fm(RADIO_VOLUME_MAX, false) == (0xB001u | BOARD_VOLUME_FM_TOP << 4));
	for (unsigned step = 2; step <= RADIO_VOLUME_MAX; step++) {
		assert((board_volume_fm(step, false) & 0xFC0Fu) == 0xB001u);
		assert(board_volume_fm(step, false) > board_volume_fm(step - 1u, false));
		// An even rise: two codes a step (about 1 dB), three at most where the rounding catches up
		unsigned rise = (unsigned)((board_volume_fm(step, false) - board_volume_fm(step - 1u, false)) >> 4);
		assert(rise >= 2u && rise <= 3u);
	}
	// The floor Dave picked by ear (fine gain code 0, DAC 1) and the unchanged top (code 63)
	assert(board_volume_fm(1, false) == 0xB001u && board_volume_fm(RADIO_VOLUME_MAX, false) == 0xB3F1u);
	assert(board_volume_fm(255, false) == board_volume_fm(RADIO_VOLUME_MAX, false));
	assert(board_volume_fm(0, true) == 0xB281);
	assert(board_volume_fm(1, true) == 0xB281);
	assert(board_volume_fm(16, true) == 0xB287);
	assert(board_volume_fm(255, true) == 0xB28F);
	// The line out: -31 dB (the DAC's floor) at step 1, 0 dB BOARD_VOLUME_TOP_DB steps under the top, the top at
	// BOARD_VOLUME_TOP_DB, 1 dB a step over 0 dB, and at least 1 dB (one DAC code) between any two steps
	const unsigned zero = RADIO_VOLUME_MAX - BOARD_VOLUME_TOP_DB;
	assert(board_volume_db(0) == HRC7000_DAC_MIN_DB && board_volume_db(1) == HRC7000_DAC_MIN_DB);
	assert(board_volume_db(zero) == 0 && board_volume_db(RADIO_VOLUME_MAX) == BOARD_VOLUME_TOP_DB);
	assert(board_volume_db(255) == BOARD_VOLUME_TOP_DB);
	for (unsigned step = 2; step <= RADIO_VOLUME_MAX; step++) {
		int d = board_volume_db(step) - board_volume_db(step - 1u);
		assert(d >= 1 && d <= 2);
		assert(step <= zero || d == 1);
	}
	quad_dec_t q;
	quad_init(&q, 2, QUAD_REST_EQUAL, QUAD_AB(0, 0));
	assert(quad_sample(&q, QUAD_AB(0, 1)) == 0); // B leads A
	assert(quad_sample(&q, QUAD_AB(1, 1)) == 1);
	assert(quad_sample(&q, QUAD_AB(0, 1)) == 0); // A leads B
	assert(quad_sample(&q, QUAD_AB(0, 0)) == -1);
	printf("preflashTest: %ld seeded pin states, the volume steps and encoder directions passed\n", fuzz_iters(1000));
	return 0;
}
