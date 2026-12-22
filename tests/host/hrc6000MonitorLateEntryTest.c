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
				// While the filter is a code the engine relabels every voice burst with it (cc_fix), and the fake chip
				// hands over any code, so Monitor Off for a code other than the channel's is no reference: Monitor On
				// is then compared with Monitor On for the channel's own code
				int ref = heard == 2 ? off : late_entry((le_t)how, -1, 2, chips[c]);
				if (on < ref) {
					printf("  REPRO (driver): %s call cc%d %s: reference delivers %d voice bursts, monitor on only %d\n",
					       chip_name[c], heard, le_name[how], ref, on);
					bad++;
				}
			}
	dev.chip = c6;
	CHECK(bad == 0);
}

// The saved Monitor setting is not there when the channel is selected: the UI latches it on the next view it observes
// after the select, at most about 100 ms later (hear_all_tick), with the call already running. The channel is the same,
// so dmr_call_configure takes the filter-change path and modem_apply skips configure: the modem gets set_cc_filter(-1)
// and rx_lock_slot(0) only, with no receiver restart (checked below through rx_restarts and lock_ts). A repeater channel
// locks the modem to the channel's slot (lock_slot) until the monitor hears both; a simplex channel never locks.
//
// A repeater call is BS sync with a stable alternating CACH (the TC of each 30 ms slot), so the engine knows which slot
// carries the call and its slot gate (tr_slot_ok, lock_ts) is exercised. A simplex call is MS sync with no CACH.
// Scope: synthetic burst delivery. The page-2 caller LC is zero, so no talkgroup is named and nothing here checks that
// a call is eligible for the monitor or the channel's target; the fake chip hands any color code to the engine, and the
// engine relabels it with the filter's code while the filter is a code (cc_fix), so a Monitor Off count for another
// color code than the channel's is no reference: the heard code is the channel's for every comparison with Monitor Off.
typedef struct {
	bool repeater;	// BS sync and an alternating CACH, else MS sync and a constant TC
	int8_t lock_ts;	// the channel's slot before the latch (repeater only; 0 for simplex)
	int8_t call_ts;	// the slot the call is on (repeater only)
} lcfg_t;

typedef struct {
	int voices;		// voice bursts delivered from the latch on (the whole call when there is no latch)
	int other_cc;		// ... of those, bursts whose color code is not the one heard
	int8_t filter;		// the receive filter at the end
	int8_t lock_before, lock_after;
	uint32_t restarts;	// receiver restarts from the latch to the end (alignment and the end of the call restart too)
	uint32_t restarts_cmd;	// ... by the command reason (configure, a new code): the latch must cause none
	int closed_pre, closed_post;	// repeater ticks that closed the other slot's receive (0x41 = 0), before and after the latch
} lres_t;

static int voices_count(uint8_t heard_cc, int *other)
{
	int v = 0;

	drain();
	for (int i = 0; i < nev; i++)
		if (evs[i].kind == DMR_EV_BURST_RX && bursts[i].kind == DMR_BURST_VOICE) {
			v++;
			*other += bursts[i].cc != heard_cc;
		}
	nev = 0;
	return v;
}

// One tick of the repeater's CACH: the slot starting at the next tick is TS1 on odd ticks, TS2 on even ones; 0x52 bit 2
// at the interrupt is the TC of the slot that just ended (hrc6000DmrTest.c, the repeater tests)
static bool cach_tick(uint32_t t)
{
	uint32_t next = eng.tick + 1;

	rd[4][0x52] = (next & 1) ? 0x04 : 0x00;
	log_reset();
	ts_at(t);
	return last_write(4, 0x41) == 0x00;
}

static lres_t latch_mid_call(const uint8_t *seq, int n, int at, uint8_t heard_cc, const hrc_chip_t *chip, const lcfg_t *lc)
{
	lres_t r;
	uint32_t t = 14000000;
	int other = 0, voices = 0;

	memset(&r, 0, sizeof(r));
	dev.chip = chip;
	fresh_engine();
	dmr_config_t cfg = { .own_id = 9990001, .cc = 2, .access = DMR_ACCESS_POLITE_CC, .repeater = lc->repeater };
	hrc6000_dmr_configure(&eng, &cfg);
	hrc6000_dmr_set_cc_filter(&eng, 2);
	hrc6000_dmr_rx_lock_slot(&eng, lc->lock_ts);
	if (lc->repeater) {
		for (int k = 0; k < 16; k++, t += 30000)	// the CACH names the slots before the call starts
			r.closed_pre += cach_tick(t);
		if ((((eng.tick + 1) & 1) ? 1 : 2) != lc->call_ts) {	// the call's first burst is in the slot of the next tick
			r.closed_pre += cach_tick(t);
			t += 30000;
		}
	} else {
		for (int k = 0; k < 4; k++, t += 30000)	// the restart the channel's code asked for is done before the call
			ts_at(t);
	}
	uint32_t restarts0 = eng.st.rx_restarts, cmd0 = eng.st.rs_why[HRC6000_RS_CMD];
	r.lock_before = eng.lock_ts;
	for (int i = 0; i < n; i++) {
		if (i == at) {
			voices = 0;	// count from the latch on
			other = 0;
			restarts0 = eng.st.rx_restarts;
			cmd0 = eng.st.rs_why[HRC6000_RS_CMD];
			r.lock_before = eng.lock_ts;
			hrc6000_dmr_set_cc_filter(&eng, -1);
			hrc6000_dmr_rx_lock_slot(&eng, 0);
			r.lock_after = eng.lock_ts;
		}
		if (lc->repeater) {
			bool closed = cach_tick(t);
			memset(voice_rx, 0x40 + i, sizeof(voice_rx));
			report_at(t + 3500, seq[i], (uint8_t)(heard_cc << 4 | (rd[4][0x52] & 0x04)), 0x01);
			t += 30000;
			closed |= cach_tick(t);	// the other slot: no burst
			t += 30000;
			*(at >= 0 && i >= at ? &r.closed_post : &r.closed_pre) += closed;
		} else {
			ts_at(t);
			memset(voice_rx, 0x40 + i, sizeof(voice_rx));
			report_at(t + 3500, seq[i], (uint8_t)(heard_cc << 4), 0x00);
			t += 60000;
			ts_at(t - 30000);
		}
		voices += voices_count(heard_cc, &other);
	}
	if (eng.st.ev_overflow != 0) {
		printf("  event queue overflow in latch_mid_call: %u dropped\n", (unsigned)eng.st.ev_overflow);
		failures++;
	}
	if (at < 0)
		r.lock_after = eng.lock_ts;
	r.restarts = eng.st.rx_restarts - restarts0;	// from the latch to the end of the call: a restart is done at the next tick
	r.restarts_cmd = eng.st.rs_why[HRC6000_RS_CMD] - cmd0;
	r.voices = voices;
	r.other_cc = other;
	r.filter = eng.cc_filter;
	return r;
}

// Monitor latched at any point of a call in progress must hear at least what a radio that tuned in at that point with
// Monitor already on hears (a fresh engine fed the rest of the reports), with the filter at any code, the slot lock
// released, the color code left as heard, and no receiver restart from the latch. A repeater channel also checks the slot
// gate the driver has: while locked to the channel's slot it closes the other slot's receive (0x41) and, after the latch,
// never does. (The fake chip still reports every burst it is given, so no delivery count tests the gate.)
static void test_monitor_latch_mid_call(void)
{
	static const uint8_t sf[] = { 0x91, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0 };
	uint8_t seq[18];
	const hrc_chip_t *c6 = dev.chip;
	hrc_chip_t c5 = *c6;
	const hrc_chip_t *chips[2] = { c6, &c5 };
	static const lcfg_t cases[] = {
		{ false, 0, 0 },	// simplex
		{ true, 1, 1 },		// repeater: the call on the channel's slot
		{ true, 2, 2 },
		{ true, 1, 2 },		// repeater: the call on the other slot (only Monitor hears it)
		{ true, 2, 1 },
	};
	int bad = 0;

	c5.cc_any_rx = false;
	for (int k = 0; k < 3; k++)
		memcpy(&seq[k * 6], sf, 6);
	for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++)
		for (int c = 0; c < 2; c++)
			for (int heard = 2; heard <= 5; heard += 3)
				for (int at = 0; at < 14; at++) {
					const lcfg_t *lc = &cases[k];
					lres_t late = latch_mid_call(seq, 18, at, (uint8_t)heard, chips[c], lc);
					lres_t fresh = latch_mid_call(&seq[at], 18 - at, 0, (uint8_t)heard, chips[c], lc);
					const char *why = NULL;
					if (late.filter != -1)
						why = "filter not at any code";
					else if (late.lock_after != 0)
						why = "slot lock not released";
					else if (late.lock_before != lc->lock_ts)
						why = "slot lock was not the channel's before";
					else if (lc->repeater && lc->lock_ts != 0 && !chips[c]->tc_last_rx && late.closed_pre == 0)
						why = "the channel's slot lock closed no slot";
					else if (late.closed_post != 0)
						why = "a slot stayed closed after the latch";
					else if (late.restarts_cmd != 0)
						why = "the latch restarted the receiver (command)";
					else if (late.other_cc != 0 || fresh.other_cc != 0)
						why = "color code relabeled";
					else if (late.voices < fresh.voices)
						why = "fewer voice bursts than a fresh replay";
					if (getenv("MON_DUMP"))
						printf("  %s lock TS%d call TS%d %s call cc%d latch before report %2d: from there %2d (fresh replay %2d) filter %d lock %d>%d restarts %u\n",
						       lc->repeater ? "repeater" : "simplex ", lc->lock_ts, lc->call_ts, c ? "C5000" : "C6000", heard, at,
						       late.voices, fresh.voices, late.filter, late.lock_before, late.lock_after, (unsigned)late.restarts);
					if (why != NULL) {
						printf("  REPRO (driver latch): %s lock TS%d call TS%d %s call cc%d latch before report %d: %s (%d vs fresh %d)\n",
						       lc->repeater ? "repeater" : "simplex", lc->lock_ts, lc->call_ts, c ? "C5000" : "C6000", heard, at,
						       why, late.voices, fresh.voices);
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
