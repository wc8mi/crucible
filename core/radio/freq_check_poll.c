// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Frequency check: the board side (freq_check.h). Reads the modem's receive carrier sample through board.dmr or
// board.air and the radio's view, and hands both to the estimator.
#include "config.h"
#include "board.h"
#include "radio/radio.h"
#include "radio/ref_trim.h"
#include "radio/freq_check.h"

#if CONFIG_FREQ_CHECK

// The measuring set-up: the UI wants it (any task writes), the radio task applies it. epoch counts its changes, so the
// UI task can tell samples taken before a switch from those after; since is when the last change was made
static volatile bool measure_want;
static volatile bool measure_on;
static volatile uint32_t measure_epoch;
static volatile uint32_t measure_since_ms;

void freq_check_measure(bool on)
{
	measure_want = on;
}

void freq_check_measure_poll(bool allowed, uint32_t now_ms)
{
	if (board.radio == NULL || board.radio->rx_measure == NULL) {
		return;
	}
	bool on = measure_want && allowed;
	if (on == measure_on) {
		return;
	}
	board.radio->rx_measure(on);
	measure_since_ms = now_ms;
	measure_on = on;
	measure_epoch++;
}

// The sample source for a channel mode: the DMR modem in DMR, the air interface in an air-framed mode
static bool (*source(uint8_t mode))(rx_carrier_sample_t *)
{
#if CONFIG_DMR
	if (mode == RADIO_MODE_DMR) {
		return board.dmr != NULL ? board.dmr->rx_carrier : NULL;
	}
#endif
#if CONFIG_AIR
	if (mode != RADIO_MODE_FM) {
		return board.air != NULL ? board.air->rx_carrier : NULL;
	}
#endif
	(void)mode;
	return NULL;
}

bool freq_check_available(void)
{
	if (!ref_trim_available()) {
		return false;
	}
#if CONFIG_DMR
	if (board.dmr != NULL && board.dmr->rx_carrier != NULL) {
		return true;
	}
#endif
#if CONFIG_AIR
	if (board.air != NULL && board.air->rx_carrier != NULL) {
		return true;
	}
#endif
	return false;
}

bool freq_check_poll(freq_check_t *fc, uint32_t now_ms)
{
	static radio_view_t v;	// large: off the UI task's stack

	radio_get_view(&v);
	bool (*get)(rx_carrier_sample_t *) = source(v.ch.mode);
	rx_carrier_sample_t s;
	if (get == NULL || v.rx_sleeping || v.hotspot) {
		return false;
	}
	// A switch of the set-up changes the scale: start again, and leave out bursts until the receiver has settled
	uint32_t epoch = measure_epoch;
	if (!fc->have_epoch || epoch != fc->measure_epoch) {
		fc->have_epoch = true;
		fc->measure_epoch = epoch;
		freq_check_reset(fc);
	}
	bool measured = board.radio != NULL && board.radio->rx_measure != NULL;
	if (measured && (!measure_on || now_ms - measure_since_ms < FREQ_CHECK_HOLDOFF_MS)) {
		return false;
	}
	if (!get(&s)) {
		return false;
	}
	freq_check_ctx_t ctx = {
		.now_ms = now_ms,
		.hz = v.ch.rx_hz,
		.trim_ppb = radio_ref_trim_board(),
		.tx = v.state == RS_TX,
	};
	// A burst received before the switch but read after it is the old scale
	if (measured && s.age_us / 1000u > now_ms - measure_since_ms) {
		return false;
	}
	return freq_check_add(fc, &s, &ctx) == FC_OK;
}

#endif
