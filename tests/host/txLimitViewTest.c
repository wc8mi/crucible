// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The test TX limit of a dedicated test image (CONFIG_TX_LIMIT_TEST; radio-features.md 3.1.1) and of an ordinary one:
// the limit at the start, the core view's lines, and the framing when the reply is short of room. Built both ways.
#include <stdio.h>
#include <string.h>
#include "debuglink/debuglink.h"
#include "radio/tx_limit.h"

static int failures;
#define CHECK(cond) do { if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

#if CONFIG_TX_LIMIT_TEST
static size_t render(char *text, size_t cap, bool *full)
{
	dl_text_t t;
	dl_text_init(&t, text, cap);
	debuglink_view_txlim(&t);
	text[t.len] = '\0';
	*full = t.full;
	return t.len;
}

// What a host reads: the text is whole lines, and a txlim.hz line is there only whole (with its newline)
static void whole_lines(const char *text, size_t len)
{
	CHECK(len == 0 || text[len - 1] == '\n');
	const char *hz = strstr(text, "txlim.hz=");
	if (hz != NULL) {
		CHECK(strchr(hz, '\n') != NULL);
	}
}
#endif

int main(void)
{
#if CONFIG_TX_LIMIT_TEST
	char text[256];
	bool full;
	tx_limit_info_t l;
	uint32_t hz[TX_LIMIT_MAX];

	// The start of the image: nothing may key, before the host has said a word, and the view says so
	CHECK(!tx_limit_allows(146520000u) && !tx_limit_allows(0u));
	tx_limit_get(&l, hz, TX_LIMIT_MAX);
	CHECK(l.block && l.on && l.n == 0);
	render(text, sizeof text, &full);
	CHECK(!full);
	CHECK(strcmp(text, "txlim=block\ntxlim.n=0\ntxlim.test=1\ntxlim.hz=\ntxlim.refused=0\ntxlim.last_hz=0\n") == 0);

	// A list from a block: the exact frequencies, in order
	static const uint32_t two[] = { 146520000u, 446000000u };
	CHECK(tx_limit_set(false, two, 2));
	CHECK(tx_limit_allows(146520000u) && tx_limit_allows(446000000u) && !tx_limit_allows(146940000u));
	render(text, sizeof text, &full);
	CHECK(strstr(text, "txlim=list\ntxlim.n=2\ntxlim.test=1\ntxlim.hz=146520000,446000000\ntxlim.refused=") == text);

	// The longest list: ten frequencies of ten digits. The line fits whole and the count agrees
	uint32_t big[TX_LIMIT_MAX];
	for (int i = 0; i < TX_LIMIT_MAX; i++) {
		big[i] = 4294967290u - (uint32_t)i;
	}
	CHECK(tx_limit_set(false, big, TX_LIMIT_MAX));
	size_t whole = render(text, sizeof text, &full);
	CHECK(!full);
	CHECK(strstr(text, "txlim.n=10\ntxlim.test=1\ntxlim.hz=4294967290,4294967289,4294967288,4294967287,4294967286,4294967285,"
			   "4294967284,4294967283,4294967282,4294967281\n") != NULL);

	// Short of room, at every size: only whole lines come out, a txlim.hz line only complete, and the reply says it is
	// full (the caller then adds truncated=1, which a host takes as no proof)
	for (size_t cap = 2; cap <= whole + 1; cap++) {
		char small[256];
		size_t len = render(small, cap, &full);
		whole_lines(small, len);
		CHECK(len <= cap);
		if (cap < whole) {
			CHECK(full);
		}
	}

	// A block over a list and off: the view follows
	CHECK(tx_limit_set(true, two, 2));
	render(text, sizeof text, &full);
	CHECK(strstr(text, "txlim=block\ntxlim.n=2\n") == text && strstr(text, "txlim.hz=146520000,446000000\n") != NULL);
	CHECK(tx_limit_set(false, NULL, 0));
	render(text, sizeof text, &full);
	CHECK(strstr(text, "txlim=off\ntxlim.n=0\ntxlim.test=1\ntxlim.hz=\n") == text);
	CHECK(tx_limit_allows(146940000u));
#else
	// An ordinary image: no limit at the start, nothing blocked, and no dedicated test lines
	tx_limit_info_t l;
	tx_limit_get(&l, NULL, 0);
	CHECK(!l.on && !l.block && l.n == 0);
	CHECK(tx_limit_allows(146520000u));
#endif
	if (failures == 0) {
		printf("txLimitViewTest: ok\n");
	}
	return failures != 0;
}
