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

// Reports (class 0 numbers in the high nibble) of a late entry, then two full superframes
static int late_entry(le_t how, int8_t filter, uint8_t heard_cc, const hrc_chip_t *chip)
{
	static const uint8_t sf[] = { 0x91, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0 };
	uint8_t seq[32];
	bool fresh[32];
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
	for (int i = 0; i < n; i++)
		fresh[i] = false;
	uint32_t t = 14000000;
	for (int i = 0; i < n; i++) {
		ts_at(t);
		memset(voice_rx, 0x40 + i, sizeof(voice_rx));
		report_at(t + 3500, seq[i], (uint8_t)(heard_cc << 4), 0x00);
		t += 60000;
		ts_at(t - 30000);
	}
	drain();
	int voices = 0;
	for (int i = 0; i < nev; i++)
		voices += evs[i].kind == DMR_EV_BURST_RX && bursts[i].kind == DMR_BURST_VOICE;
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

int main(void)
{
	hrc6000_attach(&dev, &bus);
	test_monitor_late_entry_driver();
	if (failures) {
		printf("# hrc6000MonitorLateEntryTest: %d FAILED\n", failures);
		return 1;
	}
	printf("# hrc6000MonitorLateEntryTest: PASSED\n");
	return 0;
}
