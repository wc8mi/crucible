// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Transmit power tuning on the debug link (DL_CMD_PATUNE, docs/spec/debuglink.md 3.31, hal/hal_pa_tune.h): the
// tuning's description, a band's factory, own and level drive values, a band's own values stored, or all of them
// removed. A band's table is bigger than a request (DL_REQ_MAX), so it comes a row at a time (ROW) and is stored by
// COMMIT once every row is here. Only carries values: the board checks them (range, rising rows) and stores them. A
// radio without tuning answers status 4.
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
	dl_text(t, "patune.fixed=");
	for (uint8_t l = 0, n = 0; pt->level_fixed != NULL && l < pt->levels; l++) {
		if (pt->level_fixed(l)) {
			dl_text(t, n++ ? "|%u" : "%u", l);
		}
	}
	dl_text(t, "\n");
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
		if (band->first_min > band->min) {
			dl_text(t, "patune.%u.first_min=%u\n", b, band->first_min);
		}
		if (pt->row_used != NULL) {	// only from a board with rows no level uses
			dl_text(t, "patune.%u.unused=", b);
			for (uint8_t r = 0, n = 0; r < pt->rows; r++) {
				if (!pt->row_used(b, r)) {
					dl_text(t, n++ ? "|%u" : "%u", r);
				}
			}
			dl_text(t, "\n");
		}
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

// The rows of one band's SET as they arrive: row-major, rows x the band's points. Another band's ROW, a COMMIT or a
// CLEAR starts over
static struct {
	uint8_t band;		// 0xFF: none held
	uint8_t have;		// bit r: row r is here
	uint16_t values[PA_TUNE_ROWS_MAX * PA_TUNE_POINTS_MAX];
} held = { .band = 0xFFu };

static size_t row(const hal_pa_tune_t *pt, const uint8_t *req, uint16_t len, uint8_t *out)
{
	uint8_t b = req[1], r = req[2];
	const pa_tune_band_t *band = &pt->bands[b];
	if (r >= pt->rows || pt->rows > PA_TUNE_ROWS_MAX || band->points > PA_TUNE_POINTS_MAX ||
	    len != 3u + 2u * band->points) {
		return status(out, DL_ST_BAD_ARG);
	}
	if (held.band != b) {
		held.band = b;
		held.have = 0;
	}
	for (uint8_t i = 0; i < band->points; i++) {
		held.values[r * band->points + i] = (uint16_t)(req[3u + 2u * i] | (req[4u + 2u * i] << 8));
	}
	held.have |= (uint8_t)(1u << r);
	return status(out, DL_ST_OK);
}

static size_t commit(const hal_pa_tune_t *pt, uint8_t b, uint8_t *out)
{
	bool whole = held.band == b && held.have == (uint8_t)((1u << pt->rows) - 1u);
	held.band = 0xFFu;
	if (!whole) {
		return status(out, DL_ST_BAD_ARG);	// a row missing: never a table half old, half new
	}
	switch (pt->set(b, held.values)) {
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
		held.band = 0xFFu;
		if (radio_get_state() == RS_TX) {	// never change the drive under a transmission
			return status(out, DL_ST_REFUSED);
		}
		return status(out, pt->clear() ? DL_ST_OK : DL_ST_REFUSED);
	}
	if (len >= 3 && req[0] == DL_PATUNE_OP_ROW) {
		return req[1] < pt->band_count ? row(pt, req, len, out) : status(out, DL_ST_BAD_ARG);
	}
	if (len == 2 && req[0] == DL_PATUNE_OP_COMMIT) {
		if (req[1] >= pt->band_count) {
			held.band = 0xFFu;
			return status(out, DL_ST_BAD_ARG);
		}
		if (radio_get_state() == RS_TX) {
			held.band = 0xFFu;
			return status(out, DL_ST_REFUSED);
		}
		return commit(pt, req[1], out);
	}
	return status(out, DL_ST_BAD_ARG);
}
