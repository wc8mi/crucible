// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The reference trim setting (core/radio/ref_trim.c, docs/spec/radio-features.md 6.1): ppb clamped to +-10000 and
// rounded to 10 ppb (0.01 ppm) steps, then handed to the board's hal_radio_t.ref_trim; without the hook only stored.
// One value for UHF, one for VHF (below 300 MHz): the board gets the one for the band it is tuned on
#include <stdio.h>
#include "radio/ref_trim.h"

static int failures;

#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static hal_radio_t radio;
const board_t board = { .radio = &radio };

static int hook_calls;
static int16_t hook_ppb;
static bool hook_retune;	// what the hook answers: the board takes it at the next tune

static bool hook(int16_t ppb)
{
	hook_calls++;
	hook_ppb = ppb;
	return hook_retune;
}

static int32_t grid10(uint32_t hz, int16_t ppb)
{
	return ref_trim_grid_hz(hz, ppb, 10u, 1u);
}

// A reference control in 160 ppb steps (the AT1846S radios' MOD1 offset), rounded to the nearest step
static int32_t mod1(uint32_t hz, int16_t ppb)
{
	int32_t steps = (ppb + (ppb < 0 ? -80 : 80)) / 160;
	int64_t n = (int64_t)hz * steps * 160;
	return (int32_t)((n + (n < 0 ? -500000000 : 500000000)) / 1000000000);
}

int main(void)
{
	CHECK(radio_ref_trim() == 0);
	CHECK(ref_trim_clamp(0) == 0 && ref_trim_clamp(-2100) == -2100 && ref_trim_clamp(10000) == 10000);
	CHECK(ref_trim_clamp(144) == 140 && ref_trim_clamp(145) == 150 && ref_trim_clamp(-144) == -140);
	CHECK(ref_trim_clamp(-145) == -150 && ref_trim_clamp(4) == 0 && ref_trim_clamp(-4) == 0);
	CHECK(ref_trim_clamp(10001) == 10000 && ref_trim_clamp(-9995) == -10000 && ref_trim_clamp(-40000) == -10000);
	CHECK(ref_trim_clamp(-9950) == -9950 && ref_trim_clamp(-2130) == -2130);
	// Values saved with the earlier 100 ppb step stay as they were
	for (int32_t v = -10000; v <= 10000; v += 100) {
		CHECK(ref_trim_clamp(v) == v);
	}
	CHECK(ref_trim_clamp(32767) == 10000);

	// What the page shows: -4.5 ppm is -1980 Hz at 440 MHz and -648 Hz at 144 MHz; 0.1 ppm is 14.4 Hz at 144 MHz
	CHECK(ref_trim_hz_at(-4500, 440) == -1980 && ref_trim_hz_at(-4500, 144) == -648);
	CHECK(ref_trim_hz_at(100, 144) == 14 && ref_trim_hz_at(-100, 145) == -15 && ref_trim_hz_at(0, 440) == 0);
	CHECK(ref_trim_hz_at(10000, 480) == 4800 && ref_trim_hz_at(-10000, 480) == -4800);

	// A board that trims by retuning: the synthesizer frequency, within about 1 Hz of f x (1 + trim)
	CHECK(ref_trim_tune_hz(439125000u, 0) == 439125000u);
	CHECK(ref_trim_tune_hz(439125000u, -4500) == 439125000u - 1976u);	// 1976.1 Hz
	CHECK(ref_trim_tune_hz(439125000u, 10000) == 439125000u + 4391u);	// 4391.3 Hz
	CHECK(ref_trim_tune_hz(145525000u, 100) == 145525000u + 15u);		// 14.55 Hz
	CHECK(ref_trim_tune_hz(520000000u, -10000) == 520000000u - 5200u);	// the top of the bands, no overflow

	// A synthesizer with a 10 Hz word (FD6818, BK4819): 0.01 ppm at 440 MHz is 4.4 Hz, under half a step, so the
	// carrier stays; 0.02 ppm (8.8 Hz) moves it one step. -2.13 ppm is -937.2 Hz: -940
	CHECK(ref_trim_grid_hz(440000000u, 10, 10u, 1u) == 0 && ref_trim_grid_hz(440000000u, 20, 10u, 1u) == 10);
	CHECK(ref_trim_grid_hz(440000000u, -2130, 10u, 1u) == -940 && ref_trim_grid_hz(440000000u, -20, 10u, 1u) == -10);
	CHECK(ref_trim_grid_hz(144000000u, 30, 10u, 1u) == 0 && ref_trim_grid_hz(144000000u, 40, 10u, 1u) == 10);
	// A fractional synthesizer: 16.8 MHz / (4 x 2^18) = 16.02 Hz a step (SKY72310 on UHF). 0.02 ppm (8.8 Hz) is one
	// step up, 0.01 ppm (4.4 Hz) none. 440 MHz isn't on a step, so the shift is the step boundary's, within a step
	CHECK(ref_trim_grid_hz(440000000u, 0, 16800000u, 4u << 18) == ref_trim_grid_hz(440000000u, 0, 16800000u, 4u << 18));
	{
		int32_t z = ref_trim_grid_hz(440000000u, 0, 16800000u, 4u << 18);
		int32_t d = ref_trim_grid_hz(440000000u, -2130, 16800000u, 4u << 18) - z;
		CHECK(z >= -8 && z <= 8 && d >= -937 - 17 && d <= -937 + 17);
	}
	// No board hook: the exact share, rounded to the Hz; the least shift is 0.01 ppm's
	CHECK(ref_trim_shift_hz(440000000u, -2130) == -937 && ref_trim_shift_hz(144000000u, 10) == 1);

	// No board hook: no setting, the value is only kept
	CHECK(!ref_trim_available());
	CHECK(!radio_set_ref_trim(-2000));
	CHECK(radio_ref_trim() == -2000 && hook_calls == 0);

	// The board's trim gets the clamped, rounded value; the answer is the board's (a retune wanted or not)
	radio.ref_trim = hook;
	CHECK(ref_trim_available());
	hook_retune = true;
	CHECK(radio_set_ref_trim(-2104));
	CHECK(hook_calls == 1 && hook_ppb == -2100 && radio_ref_trim() == -2100);
	// The same trim again (every start applies the settings, often 0): not handed on, no retune
	CHECK(!radio_set_ref_trim(-2100) && !radio_set_ref_trim(-2103) && hook_calls == 1);
	hook_retune = false;
	CHECK(!radio_set_ref_trim(30000));
	CHECK(hook_calls == 2 && hook_ppb == 10000 && radio_ref_trim() == 10000);
	hook_retune = true;
	CHECK(radio_set_ref_trim(0));
	CHECK(hook_calls == 3 && hook_ppb == 0 && radio_ref_trim() == 0);

	// The bands' boundary: 300 MHz, the top of VHF. Every band of a board's table is on one side
	CHECK(ref_trim_vhf(136000000u) && ref_trim_vhf(174000000u) && ref_trim_vhf(299999999u));
	CHECK(!ref_trim_vhf(300000000u) && !ref_trim_vhf(400000000u) && !ref_trim_vhf(520000000u));

	// Per band (a radio that needed -2.1 ppm on UHF, -3.0 on VHF). Tuned on UHF until the first tune, so the
	// VHF value waits for a VHF tune: kept, not handed on, no retune
	hook_calls = 0;
	CHECK(radio_set_ref_trim(-2100) && hook_ppb == -2100 && hook_calls == 1);
	CHECK(!radio_set_ref_trim_vhf(-3004) && radio_ref_trim_vhf() == -3000 && hook_calls == 1);
	radio_ref_trim_tune(145500000u, true);		// a VHF receive tune: its value first
	CHECK(hook_calls == 2 && hook_ppb == -3000 && radio_ref_trim_board() == -3000);
	radio_ref_trim_tune(146520000u, true);		// the same band: nothing new
	CHECK(hook_calls == 2);
	// Now the VHF value moves the board and the UHF one waits
	CHECK(radio_set_ref_trim_vhf(-2900) && hook_ppb == -2900 && hook_calls == 3);
	CHECK(!radio_set_ref_trim(-2200) && hook_ppb == -2900 && hook_calls == 3 && radio_ref_trim() == -2200);
	// A split: transmit on UHF while receiving on VHF, then back to the receive band's value
	radio_ref_trim_tune(435000000u, false);
	CHECK(hook_calls == 4 && hook_ppb == -2200);
	radio_ref_trim_rx();
	CHECK(hook_calls == 5 && hook_ppb == -2900 && radio_ref_trim_board() == -2900);
	radio_ref_trim_rx();				// a second tx_off: nothing new
	CHECK(hook_calls == 5);
	// A simplex transmission on the receive band hands nothing over either way
	radio_ref_trim_tune(146520000u, false);
	radio_ref_trim_rx();
	CHECK(hook_calls == 5);
	// The same value on both bands: a band change hands nothing on
	(void)radio_set_ref_trim(-2900);
	radio_ref_trim_tune(440000000u, true);
	CHECK(hook_calls == 5 && radio_ref_trim_board() == -2900);
	// A board that applies at once answers false: no retune either way
	hook_retune = false;
	CHECK(!radio_set_ref_trim(-1000) && hook_calls == 6 && hook_ppb == -1000);

	// A board that says where its synthesizer puts a carrier (hal_radio_t.ref_trim_hz): its answer is shown, and the
	// least shift is its step. Without the hook, the exact share
	CHECK(ref_trim_step_hz(440000000u) == 4 && ref_trim_step_hz(144000000u) == 1);
	radio.ref_trim_hz = grid10;
	CHECK(ref_trim_shift_hz(440000000u, -2130) == -940 && ref_trim_shift_hz(440000000u, 10) == 0);
	CHECK(ref_trim_step_hz(440000000u) == 10 && ref_trim_step_hz(144000000u) == 10);
	radio.ref_trim_hz = mod1;
	CHECK(ref_trim_shift_hz(445000000u, 70) == 0 && ref_trim_shift_hz(445000000u, 80) == 71);
	CHECK(ref_trim_step_hz(445000000u) == 71 && ref_trim_step_hz(145000000u) == 23);
	radio.ref_trim = NULL;		// no trim: no board answer either
	CHECK(ref_trim_shift_hz(440000000u, -2130) == -937);

	if (failures) {
		printf("refTrimTest: %d failures\n", failures);
		return 1;
	}
	printf("refTrimTest: all passed\n");
	return 0;
}
