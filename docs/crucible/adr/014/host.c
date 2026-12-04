// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// u138: every string of every language decodes back exactly, by each method
#include <stdio.h>
#include <string.h>
#include "dec.c"

int main(void)
{
	static char a[256], b[256], c[256];
	const unsigned N[] = { EN_N, ES_N };
	int bad = 0;
	for (int l = 0; l < 2; l++) {
		for (unsigned id = 0; id < N[l]; id++) {
			dec_raw(&langs[l], id, a, sizeof a);
			dec_bpe(&langs[l], id, b, sizeof b);
			dec_huf(&langs[l], id, c, sizeof c);
			if (strcmp(a, b) || strcmp(a, c)) {
				printf("lang %d id %u: raw '%s' bpe '%s' huf '%s'\n", l, id, a, b, c);
				if (++bad > 5)
					return 1;
			}
		}
	}
	printf(bad ? "FAILED\n" : "all strings round-trip: en %u, es %u\n", N[0], N[1]);
	return bad != 0;
}
