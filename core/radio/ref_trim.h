// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Reference oscillator trim (Settings > Advanced > Freq trim UHF / VHF; docs/spec/radio-features.md 6.1): parts per
// billion of the reference, -10000..+10000 (+-10.00 ppm) in 10 ppb (0.01 ppm) steps, for a radio whose reference is
// off. A fraction of the reference moves every carrier by the same fraction, but a radio whose synthesizer or factory
// calibration differs per band can need another value on VHF than on UHF, so there are two: one for the frequencies
// below REF_TRIM_VHF_TOP_HZ, one for the rest. The radio task hands the board the value for the frequency it tunes
// (radio_ref_trim_tune) before each rx() and tx(); the board's hal_radio_t.ref_trim moves receive and transmit
// together; a radio without the hook has no setting.
//
// Threading: the setters any task; radio_ref_trim_tune and radio_ref_trim_rx the radio task. RAM only: the UI stores
// the settings (settings_t.ref_trim_ppb, ref_trim_vhf_ppb) and applies them at start-up.
#ifndef RADIO_REF_TRIM_H
#define RADIO_REF_TRIM_H

#include <stdint.h>
#include <stdbool.h>
#include "board.h"
#include "config.h"

#define REF_TRIM_MAX_PPB	10000
#define REF_TRIM_STEP_PPB	10
// The top of VHF (the ITU's 30-300 MHz): a frequency below it takes the VHF value, the rest the UHF value. Every band
// in a board's table (board.bands) lies on one side, so a band takes one value over its whole range
#define REF_TRIM_VHF_TOP_HZ	300000000u

// The VHF value applies at hz
static inline bool ref_trim_vhf(uint32_t hz)
{
	return hz < REF_TRIM_VHF_TOP_HZ;
}

// The radio has a trim (never without CONFIG_REF_TRIM, so its callers fold away)
static inline bool ref_trim_available(void)
{
	return CONFIG_REF_TRIM && board.radio != NULL && board.radio->ref_trim != NULL;
}

// What a trim moves a carrier at mhz by, in Hz (rounded to the nearest)
static inline int32_t ref_trim_hz_at(int32_t ppb, uint32_t mhz)
{
	int32_t n = ppb * (int32_t)mhz;
	return (n + (n < 0 ? -500 : 500)) / 1000;
}

// The frequency a board that trims by retuning programs its synthesizer with for hz: hz moved by ppb, rounded to the
// Hz (exact to about 1 Hz; 32-bit, so an interrupt can use it). Programming f x (1 + t) on a reference that runs
// (1 + e) puts the carrier at f x (1 + t + e): the trim cancels the error as a trimmed reference would
static inline uint32_t ref_trim_tune_hz(uint32_t hz, int32_t ppb)
{
	int32_t n = (int32_t)(hz / 10000u) * ppb;
	return hz + (uint32_t)((n + (n < 0 ? -50000 : 50000)) / 100000);
}

// What a synthesizer whose step is num / den Hz puts a carrier at hz under the trim, less hz: hz moved by ppb as
// ref_trim_tune_hz does, then onto the nearest step, as the board's driver rounds it (hal_radio_t.ref_trim_hz)
static inline int32_t ref_trim_grid_hz(uint32_t hz, int32_t ppb, uint64_t num, uint64_t den)
{
	uint64_t n = ((uint64_t)ref_trim_tune_hz(hz, ppb) * den + num / 2u) / num;
	return (int32_t)((int64_t)((n * num + den / 2u) / den) - (int64_t)hz);
}

// What a trim of ppb moves a carrier at hz by, in Hz: the board's own answer (hal_radio_t.ref_trim_hz, its
// synthesizer's or reference control's step), else the exact share
static inline int32_t ref_trim_shift_hz(uint32_t hz, int32_t ppb)
{
	if (ref_trim_available() && board.radio->ref_trim_hz != NULL) {
		return board.radio->ref_trim_hz(hz, (int16_t)ppb);
	}
	int64_t n = (int64_t)hz * ppb;
	return (int32_t)((n + (n < 0 ? -500000000 : 500000000)) / 1000000000);
}

// The least a carrier at hz moves under the trim, in Hz: the first nonzero shift as the trim grows step by step (the
// board's own step where it is coarser than REF_TRIM_STEP_PPB), 0 when none within 1 ppm
static inline int32_t ref_trim_step_hz(uint32_t hz)
{
	for (int32_t ppb = REF_TRIM_STEP_PPB; ppb <= 1000; ppb += REF_TRIM_STEP_PPB) {
		int32_t d = ref_trim_shift_hz(hz, ppb);
		if (d != 0) {
			return d < 0 ? -d : d;
		}
	}
	return 0;
}

// Clamp to +-REF_TRIM_MAX_PPB, round to the nearest REF_TRIM_STEP_PPB
static inline int16_t ref_trim_clamp(int32_t ppb)
{
	if (ppb > REF_TRIM_MAX_PPB) {
		ppb = REF_TRIM_MAX_PPB;
	} else if (ppb < -REF_TRIM_MAX_PPB) {
		ppb = -REF_TRIM_MAX_PPB;
	}
	int32_t half = ppb < 0 ? -REF_TRIM_STEP_PPB / 2 : REF_TRIM_STEP_PPB / 2;
	return (int16_t)((ppb + half) / REF_TRIM_STEP_PPB * REF_TRIM_STEP_PPB);
}
#if CONFIG_REF_TRIM
// Set the UHF trim (clamped and rounded) and, while the radio is tuned on UHF, hand it to the board when it differs
// from the one the board has. True when the board takes it at the next tune: the caller then asks for one
// (radio_req_retune)
bool radio_set_ref_trim(int32_t ppb);
// The same for the VHF trim, handed to the board while the radio is tuned on VHF
bool radio_set_ref_trim_vhf(int32_t ppb);
// The trims last set (0 until the first call)
int16_t radio_ref_trim(void);
int16_t radio_ref_trim_vhf(void);
// The trim the board has now: the value for the band last tuned
int16_t radio_ref_trim_board(void);
// Before the radio task tunes the board to hz: hands the board hz's band value when it differs from the one it has.
// rx: a receive tune, the frequency radio_ref_trim_rx goes back to. No retune is needed: the tune that follows takes it
void radio_ref_trim_tune(uint32_t hz, bool rx);
// Before the board goes back to the last receive tune (tx_off, dmr_tx_end): the receive band's value, which a split
// across the bands' boundary had changed for the transmission
void radio_ref_trim_rx(void);
#else
static inline bool radio_set_ref_trim(int32_t ppb) { (void)ppb; return false; }
static inline bool radio_set_ref_trim_vhf(int32_t ppb) { (void)ppb; return false; }
static inline int16_t radio_ref_trim(void) { return 0; }
static inline int16_t radio_ref_trim_vhf(void) { return 0; }
static inline int16_t radio_ref_trim_board(void) { return 0; }
static inline void radio_ref_trim_tune(uint32_t hz, bool rx) { (void)hz; (void)rx; }
static inline void radio_ref_trim_rx(void) {}
#endif

#endif
