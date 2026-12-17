// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// YSF receive (ysf.h): the framer's table for the mode and its hooks. The sync is 20 symbols; the head
// hook takes a frame once the FICH behind it decodes (four Golay words and a CRC), or, inside a call, places a frame
// whose FICH is lost in a fade by the call's order for a few frames.
#include "ysf.h"
#include "../../hal/hal_radio.h"

#define COAST_FRAMES	3	// frames in a row taken without a FICH inside a call

static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	ysf_rx_t *rx = ctx;
	int errs = ysf_fich_get(f->hard, f->soft, &rx->work, &rx->cur);

#if CONFIG_YSF_WX_RETRY
	rx->cur_retried = false;
	// Once more from the hard decisions, with the same Golay words and CRC. Only a data transmission's FICH is
	// taken from it: a call's frames are received as ever
	if (errs < 0 && !rx->in_voice && f->soft != NULL && rx->wx_gate != NULL && rx->wx_gate->open()) {
		ysf_fich_t fich;
		int e = ysf_fich_get(f->hard, NULL, &rx->work, &fich);

		if (e >= 0 && fich.dt == YSF_DT_DATA) {
			rx->cur = fich;
			rx->cur_retried = true;
			errs = e;
		}
	}
#endif
	if (errs < 0) {
		if (!rx->in_call || rx->coasted >= COAST_FRAMES)
			return 0;
		rx->coasted++;
		rx->cur_errs = -1;
		return YSF_FRAME_SYMS;
	}
#if CONFIG_YSF_WX_RETRY
	if (!rx->cur_retried)		// a frame placed by a retry leaves the coasting as it was
#endif
		rx->coasted = 0;
	rx->cur_errs = (int8_t)(errs > 127 ? 127 : errs);
	return YSF_FRAME_SYMS;
}

static void rx_frame(const air_frame_t *f, void *ctx)
{
	ysf_rx_t *rx = ctx;
	ysf_rx_frame_t fr;

	fr.fich_errs = rx->cur_errs;
	fr.fich = rx->cur;
	fr.flags = f->flags;
	fr.t_us = f->t_us;
	fr.rssi_dbm = f->rssi_dbm;
	fr.hard = f->hard;
	fr.soft = f->soft;
#if CONFIG_YSF_WX_RETRY
	fr.fich_retried = rx->cur_errs >= 0 && rx->cur_retried;
#endif
	if (rx->cur_errs >= 0
#if CONFIG_YSF_WX_RETRY
	    && !fr.fich_retried
#endif
	   )
		rx->in_call = rx->cur.fi == YSF_FI_HEADER || rx->cur.fi == YSF_FI_COMMS;
	if (rx->frame)
		rx->frame(&fr, rx->ctx);
}

static void rx_lost(void *ctx)
{
	ysf_rx_t *rx = ctx;

	rx->in_call = false;
	rx->coasted = 0;
	if (rx->lost)
		rx->lost(rx->ctx);
}

// The mode at an outer deviation: Wide 2700 Hz, Narrow 1350 Hz (ADR 005 5); everything else the same
#define YSF_AIR_MODE(dev) { \
	.name = "YSF", \
	.profile = YSF_AIR_PROFILE(dev), \
	.frame_syms = YSF_FRAME_SYMS, \
	.head_syms = YSF_HEAD_SYMS, \
	.lost_frames = 4,			/* 400 ms without a sync */ \
	.head = rx_head, \
	.rx_frame = rx_frame, \
	.rx_lost = rx_lost, \
}

const air_mode_t ysf_air_mode = YSF_AIR_MODE(2700);
const air_mode_t ysf_air_mode_narrow = YSF_AIR_MODE(1350);

void ysf_rx_init(ysf_rx_t *rx, void (*frame)(const ysf_rx_frame_t *f, void *ctx), void (*lost)(void *ctx), void *ctx)
{
	rx->frame = frame;
	rx->lost = lost;
	rx->ctx = ctx;
	rx->cur_errs = -1;
	rx->in_call = false;
	rx->coasted = 0;
#if CONFIG_YSF_WX_RETRY
	rx->wx_gate = NULL;
	rx->cur_retried = false;
	rx->in_voice = false;
#endif
}
