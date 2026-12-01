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
	if (get == NULL || v.rx_sleeping || v.hotspot || !get(&s)) {
		return false;
	}
	freq_check_ctx_t ctx = {
		.now_ms = now_ms,
		.hz = v.ch.rx_hz,
		.trim_ppb = radio_ref_trim_board(),
		.tx = v.state == RS_TX,
	};
	return freq_check_add(fc, &s, &ctx) == FC_OK;
}

#endif
