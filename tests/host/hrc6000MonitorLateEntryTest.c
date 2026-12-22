// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Digital monitor at the HR_C6000 driver: a call already in progress (late entry) as the chip reports it, through the
// real slot engine, with the receive filter Monitor Off sets (the channel's color code) and the one Monitor On sets
// (any code). What the filter passes with Monitor Off the filter -1 must pass too, whichever chip (cc_any_rx or not).
// Takes hrc6000DmrTest.c whole for its fake chip (main renamed). Docs: docs/dev/monitor-scenarios.md
#define main hrc_dmr_main
#include "hrc6000DmrTest.c"
#undef main

// How a late entry reaches the chip's reports
typedef enum {
	LE_A_B,		// voice sync A, then B numbered (the first superframe seen from its start)
	LE_A_STALE,	// A, then the chip's stale number repeated (the call is in a code other than 0x1F's; test_rx_late_entry_stale_number)
	LE_A_GAP,	// A, B's report missed, then C...: no B at all
	LE_N
} le_t;
static const char *const le_name[LE_N] = { "A,B numbered", "A,stale numbers", "A,B missed" };

// Voice bursts delivered since the last call; the engine's event queue is drained at every report so that none is
// dropped (ev_overflow), which would read as a missed call
static int voices_now(void)
{
	int v = 0;

	drain();
	for (int i = 0; i < nev; i++)
		v += evs[i].kind == DMR_EV_BURST_RX && bursts[i].kind == DMR_BURST_VOICE;
	nev = 0;
	return v;
}

// One report of a call: its timeslot interrupts, the report, then the delivered voice bursts
static int step(uint32_t *t, int i, uint8_t r51, uint8_t heard_cc)
{
	ts_at(*t);
	memset(voice_rx, 0x40 + i, sizeof(voice_rx));
	report_at(*t + 3500, r51, (uint8_t)(heard_cc << 4), 0x00);
	*t += 60000;
	ts_at(*t - 30000);
	return voices_now();
}

// Reports (class 0 numbers in the high nibble) of a late entry, then two full superframes
static int late_entry(le_t how, int8_t filter, uint8_t heard_cc, const hrc_chip_t *chip)
{
	static const uint8_t sf[] = { 0x91, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0 };
	uint8_t seq[32];
	int n = 0;

	dev.chip = chip;
	fresh_engine();
	if (filter >= 0)
		hrc6000_dmr_set_cc_filter(&eng, filter);
	seq[n++] = 0x91;
	if (how == LE_A_B)
		memcpy(&seq[n], &sf[1], 5), n += 5;
	else if (how == LE_A_STALE)
		for (int i = 0; i < 5; i++)
			seq[n++] = 0xE0;
	else {
		seq[n++] = 0xB0;	// C: B was never reported
		seq[n++] = 0xC0;
		seq[n++] = 0xD0;
		seq[n++] = 0xE0;
	}
	for (int k = 0; k < 2; k++)
		memcpy(&seq[n], sf, 6), n += 6;
	uint32_t t = 14000000;
	int voices = 0;
	for (int i = 0; i < n; i++)
		voices += step(&t, i, seq[i], heard_cc);
	if (eng.st.ev_overflow != 0) {
		printf("  event queue overflow in late_entry: %u dropped\n", (unsigned)eng.st.ev_overflow);
		failures++;
	}
	return voices;
}

static void test_monitor_late_entry_driver(void)
{
	const hrc_chip_t *c6 = dev.chip;
	hrc_chip_t c5 = *c6;
	const hrc_chip_t *chips[2] = { c6, &c5 };
	static const char *const chip_name[2] = { "HR_C6000 (cc_any_rx)", "HR_C5000 (follow)" };
	int bad = 0;

	c5.cc_any_rx = false;
	for (int c = 0; c < 2; c++)
		for (int heard = 2; heard <= 5; heard += 3)
			for (int how = 0; how < LE_N; how++) {
				int off = late_entry((le_t)how, 2, (uint8_t)heard, chips[c]);	// Monitor off: the channel's code
				int on = late_entry((le_t)how, -1, (uint8_t)heard, chips[c]);	// Monitor on: any code
				if (getenv("MON_DUMP"))
					printf("  %-22s call cc%d %-16s delivered: monitor off %2d, on %2d\n", chip_name[c], heard,
					       le_name[how], off, on);
				if (on < off) {
					printf("  REPRO (driver): %s call cc%d %s: monitor off delivers %d voice bursts, on only %d\n",
					       chip_name[c], heard, le_name[how], off, on);
					bad++;
				}
			}
	dev.chip = c6;
	CHECK(bad == 0);
}

// The saved Monitor setting is not there when the channel is selected: the UI latches it about 100 ms later (hear_all_tick),
// with the call already running. The channel is the same, so dmr_call_configure takes the filter_change path and
// modem_apply (dmr_call.c) skips configure: it writes only set_cc_filter and rx_lock_slot. A repeater channel locks the
// modem to the channel's slot (lock_slot) until the monitor hears both; a simplex channel never locks.
// Reports (class 0 numbers) of a call whose first report is the first of `seq`; the filter turns from the channel's code
// to any code before report `at` (at < 0: never). Returns the voice bursts delivered from that report on.
static int latch_mid_call(const uint8_t *seq, int n, int at, uint8_t heard_cc, const hrc_chip_t *chip, bool repeater,
			  int8_t *filter_after)
{
	uint32_t t = 14000000;
	int voices = 0;

	dev.chip = chip;
	fresh_engine();
	dmr_config_t cfg = { .own_id = 9990001, .cc = 2, .access = DMR_ACCESS_POLITE_CC, .repeater = repeater };
	hrc6000_dmr_configure(&eng, &cfg);
	hrc6000_dmr_set_cc_filter(&eng, 2);
	hrc6000_dmr_rx_lock_slot(&eng, repeater ? 1 : 0);
	for (int i = 0; i < n; i++) {
		if (i == at) {
			voices = 0;	// count from the latch on
			hrc6000_dmr_set_cc_filter(&eng, -1);
			hrc6000_dmr_rx_lock_slot(&eng, 0);
		}
		voices += step(&t, i, seq[i], heard_cc);
	}
	if (eng.st.ev_overflow != 0) {
		printf("  event queue overflow in latch_mid_call: %u dropped\n", (unsigned)eng.st.ev_overflow);
		failures++;
	}
	*filter_after = eng.cc_filter;
	return voices;
}

// Monitor latched at any point of a call in progress must hear at least what a radio that tuned in at that point with
// Monitor already on hears (a fresh engine fed the rest of the reports), and the filter must end at any code
static void test_monitor_latch_mid_call(void)
{
	static const uint8_t sf[] = { 0x91, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0 };
	uint8_t seq[18];
	const hrc_chip_t *c6 = dev.chip;
	hrc_chip_t c5 = *c6;
	const hrc_chip_t *chips[2] = { c6, &c5 };
	int bad = 0;

	c5.cc_any_rx = false;
	for (int k = 0; k < 3; k++)
		memcpy(&seq[k * 6], sf, 6);
	for (int rep = 0; rep < 2; rep++)
		for (int c = 0; c < 2; c++)
			for (int heard = 2; heard <= 5; heard += 3)
				for (int at = 0; at < 14; at++) {
					int8_t f_late, f_fresh, f_off;
					int late = latch_mid_call(seq, 18, at, (uint8_t)heard, chips[c], rep, &f_late);
					int off = latch_mid_call(seq, 18, -1, (uint8_t)heard, chips[c], rep, &f_off);	// for the dump only
					int fresh = latch_mid_call(&seq[at], 18 - at, 0, (uint8_t)heard, chips[c], rep, &f_fresh);
					if (getenv("MON_DUMP"))
						printf("  %s %s call cc%d latch before report %2d: from there %2d (fresh replay %2d, monitor off whole call %2d) filter %d\n",
						       rep ? "repeater" : "simplex ", c ? "C5000" : "C6000", heard, at, late, fresh, off, f_late);
					if (f_late != -1 || late < fresh) {
						printf("  REPRO (driver latch): %s %s call cc%d latch before report %d: %d voice bursts after it, a fresh replay of the rest gives %d (filter %d)\n",
						       rep ? "repeater" : "simplex", c ? "C5000" : "C6000", heard, at, late, fresh, f_late);
						bad++;
					}
				}
	dev.chip = c6;
	CHECK(bad == 0);
}

int main(void)
{
	hrc6000_attach(&dev, &bus);
	test_monitor_late_entry_driver();
	test_monitor_latch_mid_call();
	if (failures) {
		printf("# hrc6000MonitorLateEntryTest: %d FAILED\n", failures);
		return 1;
	}
	printf("# hrc6000MonitorLateEntryTest: PASSED\n");
	return 0;
}
