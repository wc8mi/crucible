// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The MMDVM hotspot's YSF mode, one entry of the raw air modes (see hotspotYsf.h, hotspotAir.h,
// docs/spec/hotspot-ysf.md)
#include "config.h"
#if CONFIG_HOTSPOT_YSF	// the whole file
#include <string.h>
#include "hotspot/hotspotYsf.h"
#include "hotspot/mmdvm.h"
#include "ysf/ysf.h"
#include "../../hal/hal_radio.h"

_Static_assert((HOTSPOT_YSF_RING & (HOTSPOT_YSF_RING - 1)) == 0 && HOTSPOT_YSF_RING <= 128,
	       "the ring's free-running byte indexes need a power of two");
_Static_assert(HOTSPOT_YSF_RING * HOTSPOT_YSF_FRAME_BYTES <= HOTSPOT_AIR_RING_BYTES, "the ring outgrew the shared one");
_Static_assert(HOTSPOT_YSF_FRAME_BYTES == YSF_FRAME_BYTES && YSF_FRAME_BYTES <= HOTSPOT_AIR_FRAME_MAX,
	       "an MMDVM YSF frame is one air frame");
_Static_assert(HOTSPOT_AIR_CALL_LEN >= 7, "the screen's call signs: six characters");

// A lock starts on a sync with at most this many symbols wrong (MMDVM: two bits of 40); locked, the framer's own limit
// (three symbols, MMDVM four bits) holds it
#define START_ERRS	1

static uint16_t rx_head(const air_frame_t *f, void *ctx);
static void rx_frame(const air_frame_t *f, void *ctx);
static void rx_lost(void *ctx);

// YSF's profile and sync, the radio's own receiver's (ysf.h). The hook sees the sync only: the host reads the FICH.
// Wide (outer symbols 2.7 kHz), or low deviation, half of it, when SET_CONFIG asks (MMDVMHost LowDeviation=1)
#define MODE(dev) { \
	.name = "YSF MMDVM", \
	.profile = YSF_AIR_PROFILE(dev), \
	.frame_syms = YSF_FRAME_SYMS, \
	.head_syms = YSF_SYNC_SYMS, \
	.lost_frames = 4,		/* as MMDVM: three frames without a sync still go up, the fourth is YSF_LOST */ \
	.head = rx_head, \
	.rx_frame = rx_frame, \
	.rx_lost = rx_lost, \
}
static const air_mode_t mode = MODE(2700);
static const air_mode_t mode_lo = MODE(1350);
const air_mode_t *const hotspot_ysf_air_mode = &mode;
const air_mode_t *const hotspot_ysf_air_mode_lo = &mode_lo;

// The receiver's state, in the shared layer's lent memory (the receive hooks' context): the provider's task
typedef struct {
	volatile bool lock;		// a call is being heard: every frame goes up
} rx_t;
_Static_assert(sizeof(rx_t) <= HOTSPOT_AIR_RX_BYTES, "YSF's receive state outgrew the shared layer's room for it");

static uint32_t head_ok, head_bad;
static bool lodev;		// the last SET_CONFIG asked for low deviation (host link task)
// The screen's last call (host link task only): a header or terminator the host wrote, decoded at the next poll
static bool net_due;
static uint8_t net_buf[YSF_FRAME_BYTES];

// The last call read, either direction (since boot); serial counts the calls noted, shown is the serial the screen's
// view has
static struct {
	char src[YSF_CS_LEN + 1], dst[YSF_CS_LEN + 1];
	uint8_t dgid;
	bool from_net;
	uint8_t serial, shown;
} last_call;

// ---- Receive (provider's task) ----

// Searching, a lock starts on a sync with at most START_ERRS symbols wrong; locked, every frame goes up, sync or not,
// until the framer gives up (lost_frames). There is no end to look for: MMDVM leaves that to the host
static uint16_t rx_head(const air_frame_t *f, void *ctx)
{
	rx_t *m = ctx;
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0;

	if (!m->lock) {
		if (!sync || f->sync_errs > START_ERRS) {
			return 0;
		}
		m->lock = true;
	}
	return YSF_FRAME_SYMS;
}

// A whole frame from its sync: up as YSF_DATA, its flag 1 when the frame had a sync (as MMDVM)
static void rx_frame(const air_frame_t *f, void *ctx)
{
	bool sync = (f->flags & AIR_FRAME_NO_SYNC) == 0;

	(void)ctx;
	if (f->nsyms != YSF_FRAME_SYMS || f->offset != 0) {
		return;
	}
	if (!sync) {
		hotspot_air_stats.rx_flywheel++;
	}
	hotspot_air_stats.rx_frames++;
	hotspot_air_up(MMDVM_YSF_DATA, sync ? 1 : 0, f->hard, f->rssi_dbm);
}

static void rx_lost(void *ctx)
{
	rx_t *m = ctx;

	m->lock = false;
	hotspot_air_stats.rx_lost++;
	hotspot_air_up(MMDVM_YSF_LOST, 0, NULL, 0);
}

// ---- The last call, for the screen (host link task) ----

// A call sign field as text: trailing spaces cut, anything not printable as '?'
static void cs_text(char *out, const uint8_t *field)
{
	uint8_t n = YSF_CS_LEN;

	while (n > 0 && field[n - 1] == ' ') {
		n--;
	}
	for (uint8_t i = 0; i < n; i++) {
		out[i] = (field[i] >= 0x20 && field[i] < 0x7F) ? (char)field[i] : '?';
	}
	out[n] = '\0';
}

// The FICH (Golay words, the convolutional code and its CRC) says what the frame is. Not inlined: the work area is on
// this task's stack only for this call, off the paths that answer the host (the stack check counts it)
static __attribute__((noinline)) bool is_head(const uint8_t *frame, ysf_fich_t *fich)
{
	ysf_fec_work_t w;

	return (ysf_fich_get(frame, NULL, &w, fich) >= 0) && (fich->fi == YSF_FI_HEADER || fich->fi == YSF_FI_TERM);
}

// A header's or terminator's CSD1 holds the destination and the source; the DG-ID is the FICH's. A destination of
// five stars and a radio ID names no one: it shows as ALL
static __attribute__((noinline)) void note_head(const uint8_t *frame, const ysf_fich_t *fich, bool from_net)
{
	ysf_fec_work_t w;
	uint8_t csd1[YSF_CSD_BYTES];

	if (ysf_csd_get(frame, NULL, 0, &w, csd1) < 0) {
		head_bad++;
		return;
	}
	head_ok++;
	if (memcmp(csd1, "*****", 5) == 0) {
		strcpy(last_call.dst, "ALL");	// "*****" and the caller's radio ID: a call to all (ysf.md)
	} else {
		cs_text(last_call.dst, csd1);
	}
	cs_text(last_call.src, csd1 + YSF_CS_LEN);
	last_call.dgid = fich->dgid;
	last_call.from_net = from_net;
	last_call.serial++;
}

// ---- The entry's hooks (host link task) ----

static void up_frame(uint8_t cmd, const uint8_t *payload, uint8_t len)
{
	ysf_fich_t fich;

	if ((cmd == MMDVM_YSF_DATA) && (len > YSF_FRAME_BYTES) && is_head(payload + 1, &fich)) {
		note_head(payload + 1, &fich, false);
	}
}

// A header or terminator from the host, by its FI alone (the host's frames are clean): kept for the screen, the FICH
// and call signs decoded at the next poll, not in the path that answers the host
static void net_frame(const uint8_t *f)
{
	int fi = ysf_fich_fi_peek(f);

	if (!net_due && (fi == YSF_FI_HEADER || fi == YSF_FI_TERM)) {
		memcpy(net_buf, f, YSF_FRAME_BYTES);
		net_due = true;
	}
}

// The host's terminator ends the transmission: no hang after it. Runs in both tasks, so no FEC and no work area
static bool is_end(const uint8_t *f)
{
	return ysf_fich_fi_peek(f) == YSF_FI_TERM;
}

static bool is_header(const uint8_t *f)
{
	return ysf_fich_fi_peek(f) == YSF_FI_HEADER;
}

static void config(const uint8_t *p, uint8_t len)
{
	lodev = (len > 0) && ((p[0] & MMDVM_CONFIG_YSF_LODEV) != 0);
}

// The profile a session opens with: the deviation of the last SET_CONFIG
static const air_mode_t *air_now(void)
{
	return lodev ? &mode_lo : &mode;
}

static void poll(void)
{
	ysf_fich_t fich;

	if (net_due) {
		net_due = false;
		if (is_head(net_buf, &fich)) {
			note_head(net_buf, &fich, true);
		}
	}
}

// The view's last call: the call signs are spelled once per call, cut to the view's room
static bool view(hotspot_view_t *v)
{
	if (last_call.shown == last_call.serial) {
		return false;
	}
	last_call.shown = last_call.serial;
	v->air_call = true;
	v->air_from_net = last_call.from_net;
	v->air_group = false;		// call signs: no talkgroup
	v->air_code_name = "DG-ID";
	v->air_code = last_call.dgid;
	strncpy(v->air_src, last_call.src, HOTSPOT_AIR_CALL_LEN - 1);
	v->air_src[HOTSPOT_AIR_CALL_LEN - 1] = '\0';
	strncpy(v->air_dst, last_call.dst, HOTSPOT_AIR_CALL_LEN - 1);
	v->air_dst[HOTSPOT_AIR_CALL_LEN - 1] = '\0';
	return true;
}

static bool rx_call(const void *rx)
{
	return ((const rx_t *)rx)->lock;
}

const hotspot_air_mode_t hotspot_ysf = {
	.name = "YSF",
	.air = &mode,
	.air_now = air_now,
	.config = config,
	.mode = MMDVM_MODE_YSF,
	.mode_bit = MMDVM_MODE_BIT_YSF,
	.cmds = { MMDVM_YSF_DATA },
	.cmd_lost = MMDVM_YSF_LOST,
	.frame_bytes = YSF_FRAME_BYTES,
	.status_at = 6,			// frame offset 9, inside the base status: the SFR keeps its bytes (hotspot-air.md 3)
	.marker = NULL,			// MMDVMHost uses YSF on any modem that takes the mode bit
	.fill = 0x77,			// the preamble's pattern, as MMDVM's TX delay
	.lead_in_ms = HOTSPOT_YSF_LEAD_MS,
	.ring = HOTSPOT_YSF_RING,
	.prebuffer = HOTSPOT_YSF_PREBUFFER,
	.prebuffer_ms = HOTSPOT_YSF_PREBUFFER_MS,
	.hang_frames = HOTSPOT_YSF_HANG_FRAMES,
	.is_end = is_end,
	.is_header = is_header,
	.rx_call = rx_call,
	.net_frame = net_frame,
	.up_frame = up_frame,
	.poll = poll,
	.view = view,
};

void hotspot_ysf_register(void)
{
	head_ok = head_bad = 0;
	net_due = lodev = false;
	memset(&last_call, 0, sizeof(last_call));
	hotspot_air_register(&hotspot_ysf);
}

void hotspot_ysf_init(const hal_air_t *a, hotspot_send_fn send)
{
	hotspot_air_init(a, send);
	hotspot_ysf_register();
}

void hotspot_ysf_get_stats(hotspot_ysf_stats_t *s)
{
	s->head_ok = head_ok;
	s->head_bad = head_bad;
	s->lodev = lodev;
}

#endif	// CONFIG_HOTSPOT_YSF
