// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 lyra XE1POC
// Copyright (c) 2026 David Behnke
// A D-STAR call's stream of frames (dstar.h): where a call starts and ends, and what its slow data carries (JARL
// D-STAR specification 6.3 to 6.8). The air framer (core/air) finds the syncs and cuts the frames; this follows the
// superframe and reassembles the message, the header a late receiver missed, and D-PRS lines.
#include <string.h>

#include "dstar.h"

#define SEQ_NONE	0xFFu
#define END_ERRS	3	// bit errors taken in the 48-bit end pattern: random bits pass once in 2^48 / 18 473

void dstar_stream_init(dstar_stream_t *s, const dstar_stream_ops_t *ops, void *ctx)
{
	memset(s, 0, sizeof *s);
	s->ops = *ops;
	s->ctx = ctx;
	s->seq = SEQ_NONE;
}

static void slow_clear(dstar_stream_t *s)
{
	s->first_ok = false;
	s->msg_mask = 0;
	s->hdr_used = 0;
	s->line_used = 0;
	s->line_skip = false;
}

void dstar_stream_reset(dstar_stream_t *s)
{
	if (s->in_call && s->ops.end)
		s->ops.end(s->ctx);
	s->in_call = false;
	s->have_header = false;
	s->seq = SEQ_NONE;
	slow_clear(s);
}

static void begin(dstar_stream_t *s, const dstar_header_t *h)
{
	if (s->in_call && s->ops.end)
		s->ops.end(s->ctx);
	s->in_call = true;
	s->have_header = h != NULL;
	slow_clear(s);
	if (s->ops.start)
		s->ops.start(h, s->ctx);
}

bool dstar_stream_header(dstar_stream_t *s, const dstar_header_t *h)
{
	if (h->flags[0] & DSTAR_FLAG_DATA)
		return false;
	begin(s, h);
	// The first voice frame carries the data sync
	s->seq = 0;
	return true;
}

// D-PRS: printable lines from '$' to CR or LF
static void line_bytes(dstar_stream_t *s, const uint8_t *b, unsigned n)
{
	for (unsigned i = 0; i < n; i++) {
		uint8_t c = b[i];
		bool gpsa;

		if (s->line_skip) {
			if (c == '\r' || c == '\n')
				s->line_skip = false;
			continue;
		}
		// NMEA can restart at '$'. GPS-A can carry one in a base-91 coordinate or a comment, so its CRC-protected
		// line is kept whole to its end
		gpsa = s->line_used >= 5 && memcmp(s->line, "$$CRC", 5) == 0;
		if (c == '$' && s->line_used != 1 && !gpsa)
			s->line_used = 0;
		if (!s->line_used && c != '$')
			continue;
		if (s->line_used == sizeof s->line || (c < ' ' && c != '\r' && c != '\n') || c > '~') {
			s->line_used = 0;
			s->line_skip = c != '\r' && c != '\n';
			continue;
		}
		s->line[s->line_used++] = c;
		if (c == '\r' || c == '\n') {
			if (s->ops.data)
				s->ops.data(s->line, s->line_used, s->ctx);
			s->line_used = 0;
		}
	}
}

static void message_block(dstar_stream_t *s, unsigned part, const uint8_t *second)
{
	char *out = s->msg + part * 5u;
	unsigned n;

	if (s->msg_mask & (1u << part))
		s->msg_mask = 0;
	memcpy(out, s->first + 1, 2);
	memcpy(out + 2, second, 3);
	for (unsigned i = 0; i < 5; i++)
		if (out[i] < ' ' || out[i] > '~')
			out[i] = ' ';
	s->msg_mask |= (uint8_t)(1u << part);
	if (s->msg_mask != 0x0F)
		return;
	n = DSTAR_MSG_CHARS;
	while (n && s->msg[n - 1] == ' ')
		n--;
	s->msg[n] = '\0';
	if (s->ops.message)
		s->ops.message(s->msg, s->ctx);
}

// A late call's header, repeated five bytes a block (type 0x5n). Radios differ in where the repeats start and what
// they interleave, so the bytes are read as a stream: the header is the last 41 that pass the FCS
static void header_bytes(dstar_stream_t *s, const uint8_t *b, unsigned n)
{
	dstar_header_t h;

	for (unsigned i = 0; i < n && !s->have_header; i++) {
		if (s->hdr_used == DSTAR_HDR_FCS_BYTES)
			memmove(s->hdr, s->hdr + 1, --s->hdr_used);
		s->hdr[s->hdr_used++] = b[i];
		if (s->hdr_used == DSTAR_HDR_FCS_BYTES && dstar_header_unpack(s->hdr, &h) &&
		    !(h.flags[0] & DSTAR_FLAG_DATA)) {
			s->have_header = true;
			if (s->ops.header)
				s->ops.header(&h, s->ctx);
		}
	}
}

static void slow_data(dstar_stream_t *s, unsigned seq, const uint8_t slow[DSTAR_SLOW_BYTES])
{
	uint8_t type;

	if (seq & 1u) {
		memcpy(s->first, slow, DSTAR_SLOW_BYTES);
		s->first_ok = true;
		return;
	}
	if (!s->first_ok)
		return;
	s->first_ok = false;
	type = s->first[0];
	switch (type & 0xF0u) {
	case 0x30u: {
		unsigned n = type & 0x0Fu;

		if (n < 1 || n > 5) {
			s->line_used = 0;
			s->line_skip = true;
			return;
		}
		line_bytes(s, s->first + 1, n < 2 ? n : 2);
		if (n > 2)
			line_bytes(s, slow, n - 2);
		return;
	}
	case 0x40u:
		if (type <= 0x43u)
			message_block(s, type - 0x40u, slow);
		return;
	case 0x50u: {
		unsigned n = type & 0x0Fu;

		if (n < 1 || n > 5)
			return;
		header_bytes(s, s->first + 1, n < 2 ? n : 2);
		if (n > 2)
			header_bytes(s, slow, n - 2);
		return;
	}
	default:
		return;
	}
}

bool dstar_stream_frame(dstar_stream_t *s, const uint8_t frame[DSTAR_FRAME_BYTES], bool sync)
{
	uint8_t voice[DSTAR_VOICE_BYTES], slow[DSTAR_SLOW_BYTES];
	unsigned seq;

	if (s->in_call && dstar_end_errs(frame) <= END_ERRS) {
		dstar_stream_reset(s);
		return false;
	}
	if (!s->in_call) {
		if (!sync)
			return false;
		begin(s, NULL);
		s->seq = 0;
	}
	if (sync && s->seq != 0) {
		// The framer realigned: what was gathered across the gap no longer lines up
		slow_clear(s);
		s->seq = 0;
	}
	seq = s->seq;
	s->seq = (uint8_t)((seq + 1u) % DSTAR_FRAMES);
	dstar_frame_decode(frame, voice, slow);
	if (seq != 0)
		slow_data(s, seq, slow);
	else
		s->first_ok = false;
	if (s->ops.voice)
		s->ops.voice(voice, s->ctx);
	return true;
}
