// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host calls from before TX inhibit, or made under it, mixed with calls made after it, for a raw-air hotspot mode
// (core/hotspot/hotspotAir.c). The test that includes this has the fake provider (prov[0], which reports no end for a
// transmission that never began), the far radio (far), press, off_in_queue, run(), and defines:
//   INHIBIT_PERIOD_MS       a frame's time
//   INHIBIT_RING            the mode's ring, in frames
//   inhibit_start()         the hotspot on in the mode
//   inhibit_make(caller)    the frames of a call of caller 0 or 1; returns how many, the end with the last
//   inhibit_send(k)         frame k to the modem
//   inhibit_refused()       a frame was answered with a NAK
#ifndef HOTSPOT_INHIBIT_CASES_H
#define HOTSPOT_INHIBIT_CASES_H

static uint32_t inhibit_mark = 1;

static void inhibit_on(void) { press = 0; }
static void inhibit_off(void) { press = ++inhibit_mark; }

static void inhibit_begin(void)
{
	inhibit_mark = 1;
	press = 1;
	off_in_queue = false;
	inhibit_start();
	prov[0].keyups = prov[0].unkeys = 0;
}

// A call made now keys once and is heard whole; nothing is left behind it
static void inhibit_fresh(int caller)
{
	uint32_t keyups = prov[0].keyups;
	unsigned starts = far.starts, ends = far.ends, n = inhibit_make(caller);

	for (unsigned k = 0; k < n; k++) {
		inhibit_send(k);
		run(INHIBIT_PERIOD_MS);
	}
	CHECK(!inhibit_refused());
	run(1500);
	CHECK(prov[0].keyups == keyups + 1 && prov[0].unkeys == prov[0].keyups && prov[0].underruns == 0);
	CHECK(far.starts == starts + 1 && far.ends == ends + 1 && !far.call.late);
}

// TX inhibit comes on while the transmitter is being filled, before it keys. However often it changes, and whether the
// host goes on with that call or not, the next call is sent, again and again with no reset between
static void test_inhibit_prefill(void)
{
	inhibit_begin();
	for (int c = 0; c < 8; c++) {
		uint32_t keyups = prov[0].keyups;
		unsigned n = inhibit_make(0);

		for (unsigned k = 0; k < 4; k++) {
			inhibit_send(k);
		}
		off_in_queue = true;
		for (int i = 0; i < 300 && off_in_queue; i++) {
			run(5);
		}
		CHECK(!off_in_queue && press == 0);
		if (c & 1) {
			run(400);
		}
		inhibit_off();
		if (c & 2) {
			inhibit_on();
			run(50);
			inhibit_off();
		}
		if (c & 4) {
			for (unsigned k = 4; k + 1 < n; k++) {	// its end is lost
				inhibit_send(k);
				run(INHIBIT_PERIOD_MS);
			}
		}
		CHECK(prov[0].keyups == keyups);
		inhibit_fresh(1);
	}
	// The mode is left, and entered again, while it is being filled
	for (unsigned k = 0; k < 4; k++) {
		inhibit_send(k);
	}
	off_in_queue = true;
	for (int i = 0; i < 300 && off_in_queue; i++) {
		run(5);
	}
	set_mode(MMDVM_MODE_IDLE);
	run(100);
	inhibit_off();
	inhibit_fresh(0);
}

// The old call has no end: another caller's goes out at once, whole, after few frames of it or a ring full of them
static void test_inhibit_stale_first(void)
{
	for (int c = 0; c < 6; c++) {
		uint32_t keyups;
		unsigned n;

		inhibit_begin();
		for (int round = 0; round < 3; round++) {
			keyups = prov[0].keyups;
			n = inhibit_make(0);
			if (c & 1) {
				inhibit_on();
			}
			for (unsigned k = 0, sent = 0; sent < ((c & 2) ? INHIBIT_RING + 4u : 3u); sent++) {
				inhibit_send(k);
				k = (k + 2 < n) ? k + 1 : 1;
			}
			inhibit_on();
			if (c & 4) {
				run(200);
			}
			(void)inhibit_refused();	// a full ring may say so
			inhibit_off();
			CHECK(prov[0].keyups == keyups);
			inhibit_fresh(1);
		}
	}
}

// The other order: a call on the air goes on to its end through TX inhibit, one made under it behind that goes nowhere,
// and the next one is sent
static void test_inhibit_fresh_first(void)
{
	inhibit_begin();
	for (int c = 0; c < 4; c++) {
		uint32_t keyups = prov[0].keyups;
		unsigned starts = far.starts, n = inhibit_make(1);

		for (unsigned k = 0; k < n; k++) {
			if (prov[0].keyups > keyups && press == inhibit_mark) {
				inhibit_on();
			}
			inhibit_send(k);
			run(INHIBIT_PERIOD_MS);
			if ((c & 1) && press == 0) {
				inhibit_off();
				inhibit_on();
			}
		}
		CHECK(press == 0);
		n = inhibit_make(0);
		for (unsigned k = 0; k < n; k++) {
			if ((c & 2) && k == 5) {
				inhibit_off();		// still the call made under it
			}
			inhibit_send(k);
			run(INHIBIT_PERIOD_MS);
		}
		run(1500);
		CHECK(prov[0].keyups == keyups + 1 && far.starts == starts + 1 && prov[0].underruns == 0);
		inhibit_off();
		inhibit_fresh(1);
	}
}

// The same caller again at once: the old call was aborted by the host leaving the mode, or by a retune, so this one isn't
// taken for more of it, though the header says the same
static void test_inhibit_abort(void)
{
	for (int c = 0; c < 4; c++) {
		uint32_t keyups;

		inhibit_begin();
		keyups = prov[0].keyups;
		if (c & 1) {
			inhibit_on();
		}
		(void)inhibit_make(0);
		for (unsigned k = 0; k < 3; k++) {
			inhibit_send(k);
		}
		inhibit_on();
		inhibit_off();
		if (c & 2) {
			hotspot_net_abort();
		} else {
			hotspot_net_idle();
		}
		CHECK(prov[0].keyups == keyups);
		inhibit_fresh(0);
	}
}

// The same caller again, with no end or abort of the call made under TX inhibit: a new call 180 ms after its last frame,
// more of the old one before that
static void test_inhibit_gap(void)
{
	for (unsigned gap = HOTSPOT_HEADER_GAP_MS - 1u; gap <= HOTSPOT_HEADER_GAP_MS + 1u; gap++) {
		inhibit_begin();
		inhibit_on();
		(void)inhibit_make(0);
		for (unsigned k = 0; k < 3; k++) {
			inhibit_send(k);
		}
		inhibit_off();
		run(gap - gap % 5u);	// run() goes by 5 ms
		now += gap % 5u;
		if (gap >= HOTSPOT_HEADER_GAP_MS) {
			inhibit_fresh(0);
			continue;
		}
		uint32_t keyups = prov[0].keyups;
		unsigned n = inhibit_make(0);
		for (unsigned k = 0; k < n; k++) {
			inhibit_send(k);
			run(INHIBIT_PERIOD_MS);
		}
		run(1500);
		CHECK(prov[0].keyups == keyups);
		inhibit_fresh(0);
	}
}

static void test_inhibit_mixed(void)
{
	test_inhibit_prefill();
	test_inhibit_stale_first();
	test_inhibit_fresh_first();
	test_inhibit_abort();
	test_inhibit_gap();
	press = 1;
}

#endif
