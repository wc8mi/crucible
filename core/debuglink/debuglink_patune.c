// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit power tuning on the debug link (DL_CMD_PATUNE, docs/spec/debuglink.md 3.31, hal/hal_pa_tune.h): the
// tuning's description, a band's factory, own and level drive values, a band's own values stored, or all of them
// removed. Only carries values: the board checks them (range, rising rows) and stores them. A radio without tuning
// answers status 4.
#include "config.h"
#include "board.h"
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_fmt.h"
#include "radio/radio.h"

static size_t status(uint8_t *out, uint8_t st)
{
	out[0] = st;
	return 1;
}

static void put16(uint8_t *p, uint16_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
}

static void info(const hal_pa_tune_t *pt, dl_text_t *t)
{
	char key[24];
	dl_text_kv_str(t, "patune.unit", pt->unit);
	dl_text(t, "patune.rows=%u\npatune.levels=%u\npatune.bands=%u\n", pt->rows, pt->levels, pt->band_count);
	for (uint8_t r = 0; r < pt->rows; r++) {
		(void)dl_fmt(key, sizeof(key), "patune.row.%u.name", r);
		dl_text_kv_str(t, key, pt->row_names[r]);
	}
	for (uint8_t b = 0; b < pt->band_count; b++) {
		const pa_tune_band_t *band = &pt->bands[b];
		(void)dl_fmt(key, sizeof(key), "patune.%u.name", b);
		dl_text_kv_str(t, key, band->name);
		dl_text(t, "patune.%u.points=%u\npatune.%u.hz=", b, band->points, b);
		for (uint8_t i = 0; i < band->points; i++) {
			dl_text(t, i ? "|%lu" : "%lu", (unsigned long)band->point_hz[i]);
		}
		dl_text(t, "\npatune.%u.min=%u\npatune.%u.max=%u\npatune.%u.ignored=%u\n", b, band->min, b, band->max, b,
			pt->ignored != NULL && pt->ignored(b) ? 1u : 0u);
	}
}

static size_t get(const hal_pa_tune_t *pt, uint8_t b, uint8_t *out, size_t cap)
{
	const pa_tune_band_t *band = &pt->bands[b];
	size_t n = 1u + 2u * ((size_t)pt->rows * band->points * 2u + (size_t)pt->levels * band->points);
	if (n > cap) {
		return status(out, DL_ST_BAD_ARG);
	}
	uint8_t *p = out + 1;
	for (uint8_t r = 0; r < pt->rows; r++) {
		for (uint8_t i = 0; i < band->points; i++, p += 2) {
			put16(p, pt->factory(b, r, i));
		}
	}
	for (uint8_t r = 0; r < pt->rows; r++) {
		for (uint8_t i = 0; i < band->points; i++, p += 2) {
			put16(p, pt->own(b, r, i));
		}
	}
	for (uint8_t l = 0; l < pt->levels; l++) {
		for (uint8_t i = 0; i < band->points; i++, p += 2) {
			put16(p, pt->level_drive(b, i, l));
		}
	}
	out[0] = DL_ST_OK;
	return n;
}

static size_t set(const hal_pa_tune_t *pt, const uint8_t *req, uint16_t len, uint8_t *out)
{
	const pa_tune_band_t *band = &pt->bands[req[1]];
	size_t count = (size_t)pt->rows * band->points;
	if (count > PA_TUNE_ROWS_MAX * PA_TUNE_POINTS_MAX || len != 2u + 2u * count) {
		return status(out, DL_ST_BAD_ARG);
	}
	uint16_t values[PA_TUNE_ROWS_MAX * PA_TUNE_POINTS_MAX];
	for (size_t i = 0; i < count; i++) {
		values[i] = (uint16_t)(req[2u + 2u * i] | (req[3u + 2u * i] << 8));
	}
	switch (pt->set(req[1], values)) {
	case PA_TUNE_OK:
		return status(out, DL_ST_OK);
	case PA_TUNE_RANGE:
	case PA_TUNE_ORDER:
		return status(out, DL_ST_BAD_ARG);
	default:
		return status(out, DL_ST_REFUSED);
	}
}

size_t debuglink_cmd_patune(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap)
{
	const hal_pa_tune_t *pt = board.pa_tune;
	if (pt == NULL) {
		return status(out, DL_ST_UNAVAILABLE);
	}
	if (len == 1 && req[0] == DL_PATUNE_OP_INFO) {
		dl_text_t t;
		out[0] = DL_ST_OK;
		dl_text_init(&t, (char *)out + 1, cap - 1);
		info(pt, &t);
		return 1 + t.len;
	}
	if (len == 2 && req[0] == DL_PATUNE_OP_GET) {
		return req[1] < pt->band_count ? get(pt, req[1], out, cap) : status(out, DL_ST_BAD_ARG);
	}
	if (len == 1 && req[0] == DL_PATUNE_OP_CLEAR) {
		if (radio_get_state() == RS_TX) {	// never change the drive under a transmission
			return status(out, DL_ST_REFUSED);
		}
		return status(out, pt->clear() ? DL_ST_OK : DL_ST_REFUSED);
	}
	if (len >= 2 && req[0] == DL_PATUNE_OP_SET) {
		if (req[1] >= pt->band_count) {
			return status(out, DL_ST_BAD_ARG);
		}
		if (radio_get_state() == RS_TX) {
			return status(out, DL_ST_REFUSED);
		}
		return set(pt, req, len, out);
	}
	return status(out, DL_ST_BAD_ARG);
}
