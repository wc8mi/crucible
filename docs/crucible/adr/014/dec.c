// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// u138 prototype decoders: the string of key id into out (cap bytes, NUL-terminated, cut to fit). Each returns the
// length written. raw is today's lookup with a copy, for a like-for-like baseline.
#include <stdint.h>
#include <string.h>
#include "tables.h"

typedef struct {
	const char *raw; const uint16_t *raw_off;
	const uint8_t *bl, *br, *bpe; const uint16_t *bpe_off;
	const uint8_t *hcount, *hsym, *huf; const uint16_t *huf_off; int hmax;
} lang_t;

#define LANG(p, P) { p##_raw, p##_raw_off, p##_bpe_l, p##_bpe_r, p##_bpe, p##_bpe_off, p##_huf_count, p##_huf_sym, \
	p##_huf, p##_huf_off, P##_HUF_MAXLEN }
const lang_t langs[] = { LANG(en, EN), LANG(es, ES) };

unsigned dec_raw(const lang_t *t, unsigned id, char *out, unsigned cap)
{
	const char *s = t->raw + t->raw_off[id / STRIDE];
	for (unsigned i = id % STRIDE; i > 0; i--)
		s += strlen(s) + 1u;
	unsigned n = 0;
	while (s[n] && n + 1 < cap) {
		out[n] = s[n];
		n++;
	}
	out[n] = 0;
	return n;
}

unsigned dec_bpe(const lang_t *t, unsigned id, char *out, unsigned cap)
{
	const uint8_t *s = t->bpe + t->bpe_off[id / STRIDE];
	for (unsigned i = id % STRIDE; i > 0; i--)
		s += strlen((const char *)s) + 1u;	// NUL is never in a pair: skipping is strlen
	uint8_t stack[16];	// pair nesting depth (measured < 16)
	unsigned n = 0, sp = 0;
	for (;;) {
		uint8_t c;
		if (sp)
			c = stack[--sp];
		else if ((c = *s++) == 0)
			break;
		while (t->bl[c]) {	// a pair: the right goes on the stack, the left is expanded first
			stack[sp++] = t->br[c];
			c = t->bl[c];
		}
		if (n + 1 < cap)
			out[n++] = (char)c;
	}
	out[n] = 0;
	return n;
}

unsigned dec_huf(const lang_t *t, unsigned id, char *out, unsigned cap)
{
	const uint8_t *p = t->huf + t->huf_off[id / STRIDE];
	unsigned skip = id % STRIDE, n = 0, bit = 0;
	for (;;) {
		// canonical decode, one bit at a time
		int code = 0, first = 0, index = 0;
		for (int len = 1; len <= t->hmax; len++) {
			code |= (p[bit >> 3] >> (7 - (bit & 7))) & 1;
			bit++;
			int count = t->hcount[len];
			if (code - count < first) {
				uint8_t c = t->hsym[index + (code - first)];
				if (c == 0) {
					if (skip == 0)
						goto done;
					skip--;
				} else if (skip == 0 && n + 1 < cap) {
					out[n++] = (char)c;
				}
				goto next;
			}
			index += count;
			first += count;
			first <<= 1;
			code <<= 1;
		}
		return 0;	// bad stream
next:		;
	}
done:
	out[n] = 0;
	return n;
}

// today's tr(): find the string, return the pointer (no copy). out gets its first byte so the call isn't dropped
unsigned dec_look(const lang_t *t, unsigned id, char *out, unsigned cap)
{
	const char *s = t->raw + t->raw_off[id / STRIDE];
	for (unsigned i = id % STRIDE; i > 0; i--)
		s += strlen(s) + 1u;
	out[0] = s[0];
	return 1;
}
