// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Quick Watch Stage 1 (Regula u247): Tools > Quick Watch — pin list, pin/unpin current, start scan of pins only.
// Stage 2 signal-bar UI (style A: header QUICK WATCH / AUTO, five 11px rows, 12 rising steps) and Stage 3
// last-heard-per-row (shared with u184) are not drawn here yet.
#include "config.h"
#if CONFIG_QUICK_WATCH
#include <string.h>
#include "ui_nav.h"
#include "ui_svc.h"
#include "fmt.h"
#include "i18n.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "radio/radio.h"
#include "radio/scan.h"
#include "radio/quickwatch.h"

enum { QW_START, QW_PIN, QW_CLEAR, QW_PINS };

static quickwatch_t qw;

static void qw_refresh(void)
{
	if (!radio_get_quickwatch(&qw))
		quickwatch_clear(&qw);
}

static void qw_persist_local(void)
{
	uint8_t rec[QUICKWATCH_REC_LEN];
	uint16_t n = quickwatch_pack(&qw, rec, sizeof rec);
	if (n == 0)
		return;
	if (qw.count == 0)
		(void)codeplug_kv_remove(CODEPLUG_KEY_QUICKWATCH);
	else
		(void)codeplug_kv_set(CODEPLUG_KEY_QUICKWATCH, rec, n);
}

void ui_quickwatch_boot(void)
{
	uint8_t buf[QUICKWATCH_REC_LEN];
	int len = codeplug_kv_get(CODEPLUG_KEY_QUICKWATCH, buf, sizeof buf);
	radio_req_quickwatch_clear();
	if (len <= 0)
		return;
	quickwatch_t tmp;
	quickwatch_unpack(&tmp, buf, (uint16_t)len);
	for (uint8_t i = 0; i < tmp.count; i++) {
		const quickwatch_pin_t *p = &tmp.pin[i];
		if (p->kind == QUICKWATCH_CHANNEL)
			radio_req_quickwatch_pin_channel(p->zone, p->pos, p->number);
		else if (p->kind == QUICKWATCH_VFO)
			radio_req_quickwatch_pin_vfo((uint8_t)p->pos, p->rx_hz, p->mode);
	}
}

static uint16_t qw_count(void)
{
	qw_refresh();
	return (uint16_t)(QW_PINS + qw.count);
}

static void qw_item(uint16_t i, ui_item_t *it)
{
	qw_refresh();
	item_num_set(it, (uint16_t)(i + 1u));
	if (i == QW_START) {
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_START, "Start Quick Watch"));
		if (qw.count == 0)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	if (i == QW_PIN) {
		const radio_view_t *v = ui_view();
		bool pinned = v->vfo ? quickwatch_find_vfo(&qw, v->ch.rx_hz) >= 0
				     : quickwatch_find_channel(&qw, v->channel_number) >= 0;
		str_copy(it->label, sizeof it->label,
			 pinned ? TR(QUICKWATCH_ROW_UNPIN_HERE, "Unpin this channel")
				: TR(QUICKWATCH_ROW_PIN_HERE, "Pin this channel"));
		if (!pinned && qw.count >= QUICKWATCH_MAX)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	if (i == QW_CLEAR) {
		str_copy(it->label, sizeof it->label, TR(QUICKWATCH_ROW_CLEAR, "Clear all pins"));
		if (qw.count == 0)
			it->flags |= UI_ITEM_DIM;
		return;
	}
	uint8_t pi = (uint8_t)(i - QW_PINS);
	const quickwatch_pin_t *p = &qw.pin[pi];
	sbuf_t b;
	sb_init(&b, it->label, sizeof it->label);
	if (p->kind == QUICKWATCH_VFO) {
		sb_str(&b, tr(TRX(QUICKWATCH_LABEL_VFO, "VFO")));
		sb_chr(&b, ' ');
		sb_freq(&b, p->rx_hz);
	} else {
		char name[CODEPLUG_NAME_LEN + 1];
		if (codeplug_channel_name(p->number, name))
			sb_str(&b, name);
		else {
			sb_chr(&b, '#');
			sb_u32(&b, p->number, 1);
		}
	}
	str_copy(it->value, sizeof it->value, TR(QUICKWATCH_VALUE_UNPIN, "Unpin"));
}

static void qw_select(uint16_t i, bool hold)
{
	(void)hold;
	qw_refresh();
	const radio_view_t *v = ui_view();
	if (i == QW_START) {
		if (qw.count == 0) {
			ui_toast(TR(QUICKWATCH_TOAST_NEED_PIN, "Pin a channel first"));
			return;
		}
#if CONFIG_DUAL_WATCH
		if (ui_st.dual.on)	// as ui_scan_toggle: a scan takes dual watch's place
			ui_dual_stop();
#endif
		ui_go_home();
		radio_req_scan(RSCAN_QUICK);
		// Toast only when the core accepted the start (view updates before the next UI frame on device;
		// host sims apply the request immediately)
		if (ui_view()->scan == SCAN_QUICK) {
			ui_st.scanning = true;
			ui_toast(TR(QUICKWATCH_TOAST_SCANNING, "Scanning pinned channels"));
		}
		return;
	}
	if (i == QW_PIN) {
		if (v->vfo) {
			if (quickwatch_find_vfo(&qw, v->ch.rx_hz) >= 0) {
				radio_req_quickwatch_unpin_vfo(v->ch.rx_hz);
				(void)quickwatch_unpin_vfo(&qw, v->ch.rx_hz);
				ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
			} else if (qw.count >= QUICKWATCH_MAX) {
				ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
				return;
			} else {
				radio_req_quickwatch_pin_vfo(v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
				(void)quickwatch_pin_vfo(&qw, v->vfo_index & 1u, v->ch.rx_hz, v->ch.mode);
				ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
			}
		} else if (v->channel_number == 0) {
			ui_toast(TR(QUICKWATCH_TOAST_CANT_PIN, "Can't pin that channel"));
			return;
		} else if (quickwatch_find_channel(&qw, v->channel_number) >= 0) {
			radio_req_quickwatch_unpin_channel(v->channel_number);
			(void)quickwatch_unpin_channel(&qw, v->channel_number);
			ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
		} else if (qw.count >= QUICKWATCH_MAX) {
			ui_toast(TR(QUICKWATCH_TOAST_FULL, "Quick Watch full (5)"));
			return;
		} else {
			radio_req_quickwatch_pin_channel(v->zone_index, v->zone_pos, v->channel_number);
			(void)quickwatch_pin_channel(&qw, v->zone_index, v->zone_pos, v->channel_number);
			ui_toast(TR(QUICKWATCH_TOAST_PINNED, "Pinned"));
		}
		qw_persist_local();
		return;
	}
	if (i == QW_CLEAR) {
		radio_req_quickwatch_clear();
		quickwatch_clear(&qw);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_CLEARED, "Pins cleared"));
		return;
	}
	uint8_t pi = (uint8_t)(i - QW_PINS);
	if (pi < qw.count) {
		radio_req_quickwatch_unpin_at(pi);
		(void)quickwatch_unpin_at(&qw, pi);
		qw_persist_local();
		ui_toast(TR(QUICKWATCH_TOAST_UNPINNED, "Unpinned"));
	}
}

static void qw_enter(void)
{
	// Always reload from the codeplug so a CPS/write that changed pins is not overwritten by stale RAM
	ui_quickwatch_boot();
	qw_refresh();
}

const ui_scr_def_t ui_quickwatch_screen = {
	.name = "quickwatch", .flags = SF_LIST | SF_NUMBERED | SF_FIELD,
	.prefix = TRN(QUICKWATCH_TITLE, "Quick Watch"),
	.hint = TRN(HINT_OK_PICK_BACK, "OK pick  Back"),
	.count = qw_count, .item = qw_item, .select = qw_select, .enter = qw_enter,
};

// Zone channel actions: pin or unpin. True when pinned after the call
bool ui_quickwatch_toggle_channel(uint16_t zone, uint16_t pos, uint16_t number)
{
	qw_refresh();
	if (quickwatch_find_channel(&qw, number) >= 0) {
		radio_req_quickwatch_unpin_channel(number);
		(void)quickwatch_unpin_channel(&qw, number);
		qw_persist_local();
		return false;
	}
	if (qw.count >= QUICKWATCH_MAX)
		return false;
	radio_req_quickwatch_pin_channel(zone, pos, number);
	(void)quickwatch_pin_channel(&qw, zone, pos, number);
	qw_persist_local();
	return true;
}

bool ui_quickwatch_channel_pinned(uint16_t number)
{
	qw_refresh();
	return quickwatch_find_channel(&qw, number) >= 0;
}

bool ui_quickwatch_full(void)
{
	qw_refresh();
	return qw.count >= QUICKWATCH_MAX;
}

#endif // CONFIG_QUICK_WATCH
