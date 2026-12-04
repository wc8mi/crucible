// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The mdc.* keys, in the aprs section as MDC-1200 rides on APRS's AFSK path (docs/spec/radio-features.md 3.8,
// docs/spec/debuglink.md): the radio-wide ID and when it is sent; with decoding built, the ID heard in this reception
// and the last one on the channel, whether the channel decodes, (hex, empty = none) and that one's age. The HIL tests read them (test_mdc1200.py)
#include "config.h"
#include "debuglink/debuglink.h"
#include "codeplug/codeplug.h"

void debuglink_view_mdc(const radio_view_t *v, const radio_settings_t *rs, uint32_t now_ms, dl_text_t *t)
{
#if CONFIG_MDC1200
	dl_text(t, "mdc.built=1\nmdc.id=%04X\nmdc.when=%u\nmdc.roger=%u\n", (unsigned)rs->fm_mdc_id, (unsigned)rs->fm_mdc_when,
		(unsigned)rs->fm_mdc_roger);
#if CONFIG_MDC1200_RX
	char src[5] = "", last[5] = "";
	if (v->mdc.source != 0) {
		dl_fmt(src, sizeof src, "%04X", (unsigned)v->mdc.source);
	}
	if (v->mdc.last_source != 0) {
		dl_fmt(last, sizeof last, "%04X", (unsigned)v->mdc.last_source);
	}
	// decode=1: the channel is FM with an MDC-1200 ID set to decode, so the decoder listens there (outside a scan)
	bool decode = v->ch.mode == RADIO_MODE_FM && v->ch.ani_type == CODEPLUG_ANI_MDC1200 &&
		      (v->ch.ani_opts & CODEPLUG_ANI_DECODE) != 0;
	dl_text(t, "mdc.rx_built=1\nmdc.decode=%u\nmdc.src=%s\nmdc.last=%s\nmdc.last_age_ms=%ld\n", (unsigned)decode, src, last,
		v->mdc.last_ms != 0 ? (long)(now_ms - v->mdc.last_ms) : -1L);
#else
	(void)v;
	(void)now_ms;
	dl_text(t, "mdc.rx_built=0\n");
#endif
#else
	(void)v;
	(void)rs;
	(void)now_ms;
	dl_text(t, "mdc.built=0\n");
#endif
}
