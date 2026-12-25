// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The screen as the radio core knows it, for the tests that run radio_sm.c without the UI: the talk channel drawn is
// reported by the UI's rules (ui_app_shown_take, radio-features.md 2.2d). Include it after radio/radio_sm.h. The screen
// is drawn before each request, poll and tick, so a test that isn't about it presses PTT on a channel already drawn.
// One that is sets screen_auto false and calls screen_drawn() where the frame comes
#ifndef SCREEN_DRAWN_H
#define SCREEN_DRAWN_H
#include <string.h>
#include "codeplug/codeplug.h"
#include "radio/radio_sm.h"

#if CONFIG_LAST_HEARD
#define LH_TO_REV(v)	((v).lh_to_rev)
#else
#define LH_TO_REV(v)	0
#endif

static bool screen_auto = true;
static unsigned *screen_reads;	// a test's count of channel reads: the screen's own aren't the radio's

static void screen_record(uint16_t number, radio_shown_t *s)
{
	channel_t ch;
	const unsigned reads = screen_reads != NULL ? *screen_reads : 0;
	if (number != 0 && codeplug_channel(number, &ch)) {
		s->id = codeplug_channel_id(&ch);
		s->number = number;
	}
	if (screen_reads != NULL) {
		*screen_reads = reads;
	}
}

static void screen_drawn(radio_sm_t *sm, uint32_t now)
{
	static radio_view_t v;
	v = sm->view;
	radio_sm_shown_view(sm, &v);
	radio_shown_t s = { .to = LH_TO_REV(v) };
#if CONFIG_SCAN
#if CONFIG_DUAL_WATCH
	if (sm->scan.kind == SCAN_DUAL && !v.sat_session) {
		const radio_dual_ref_t *r = &sm->dual[sm->dual_sel];
		if (r->vfo) {
			const channel_t *ch = sm->dual_at == sm->dual_sel && v.vfo ? &v.ch :
				(r->pos & 1u) == sm->vfo_idx ? &sm->vfo_ch : &sm->vfo_other.ch;
			s.id = codeplug_vfo_id(ch->rx_hz, ch->tx_hz, ch->mode);
		} else {
			zone_t z;
			screen_record(codeplug_zone(r->zone, &z) ? codeplug_zone_at(&z, r->pos) : 0, &s);
		}
	} else
#endif
#if CONFIG_QUICK_WATCH
	if (sm->scan.kind == SCAN_QUICK) {
		uint8_t at = sm->quickwatch.ptt_at;
		if (at >= QUICKWATCH_MAX || sm->quickwatch.pin[at].kind == QUICKWATCH_EMPTY) {
			int first = quickwatch_first_filled(&sm->quickwatch, 0);
			at = first >= 0 ? (uint8_t)first : 0;
		}
		const quickwatch_pin_t *p = &sm->quickwatch.pin[at];
		if (p->kind == QUICKWATCH_VFO) {
			s.id = codeplug_vfo_id(p->rx_hz, p->rx_hz, p->mode);
		} else if (p->kind == QUICKWATCH_CHANNEL) {
			screen_record(p->number, &s);
		}
	} else
#endif
	if (scan_on(&sm->scan) && sm->scan.phase != SCAN_PH_HOLD && sm->scan.phase != SCAN_PH_RESUME) {
		s = sm->shown;		// names no channel
		s.to = LH_TO_REV(v);
	} else
#endif
#if CONFIG_DMR_ROAMING
	if (v.roam.state == RROAM_STATE_SEARCH) {
		s = sm->shown;
		s.to = LH_TO_REV(v);
	} else
#endif
	{
		s.id = radio_talk_id(&v);
		s.number = v.channel_number;
	}
	const radio_req_t r = { .type = RREQ_SHOWN, .arg = (int32_t)(s.number | (uint32_t)s.to << 16), .arg2 = s.id };
	radio_sm_request(sm, &r, now);
}

static inline void screen_step(radio_sm_t *sm, uint32_t now)
{
	if (screen_auto) {
		screen_drawn(sm, now);
	}
}

#define radio_sm_request(sm, r, now)	(screen_step(sm, now), (radio_sm_request)(sm, r, now))
#define radio_sm_poll(sm, now)		(screen_step(sm, now), (radio_sm_poll)(sm, now))
#define radio_sm_tick(sm, now)		(screen_step(sm, now), (radio_sm_tick)(sm, now))
#endif
