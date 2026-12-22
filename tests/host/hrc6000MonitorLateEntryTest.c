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
	static const char *const chip_name[2] = { "HR_C6000 (cc_any_rx)", "cc-follow variant" };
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
				// Not vacuous: the reference must deliver (12 of the 18 voice bursts at least, measured) or zero
				// would pass against zero
				if (ref < 12 || on < ref) {
					printf("  REPRO (driver): %s call cc%d %s: reference delivers %d voice bursts (12 needed), monitor on %d\n",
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
// and rx_lock_slot(0) only, with no receiver restart. A repeater channel locks the modem to the channel's slot
// (lock_slot) until the monitor hears both; a simplex channel never locks.
//
// A repeater call is BS sync with a stable alternating CACH (the TC of each 30 ms slot). The engine's own clock: the
// timeslot interrupt T reads the TC of the slot that just ended, the one that started at tick T-1 (hrc6000_dmr.c take),
// and TS2 is the slot that starts at an even tick (hrc6000DmrTest.c: phase_ts[0] == 2). So a report after interrupt T is
// for TS1 when T is even and TS2 when T is odd, and the interrupt at T writes 0x41 (receive) for the slot that starts
// at T+1. The test derives every expectation from that, not from the engine's tables, and checks the engine's slot
// identity against it (known and not opposite).
//
// Scope: synthetic burst delivery by the engine, fed scripted reports. The page-2 caller LC is zero, so no talkgroup is
// named and nothing here checks that a call is eligible for the monitor or the channel's target. The fake chip hands any
// color code to the engine, and the engine relabels it with the filter's code while the filter is a code (cc_fix), so a
// Monitor Off count for another color code than the channel's is no reference: the heard code is the channel's for
// every comparison with Monitor Off. The "cc follow" chip variant is the HR_C6000 profile with cc_any_rx off: it varies
// the color code handling only, not the HR_C5000's register timing.
#define LATCH_REPORTS 18
typedef struct {
	bool repeater;	// BS sync and an alternating CACH, else MS sync and a constant TC
	int8_t lock_ts;	// the channel's slot before the latch (repeater only; 0 for simplex)
	int8_t call_ts;	// the slot the call is on (repeater only)
	bool fresh;	// Monitor on from the start: unlocked and any code, no latch (a radio that tuned in with Monitor on)
} lcfg_t;

typedef struct {
	int voices;		// voice bursts delivered from the latch on (the whole call when there is no latch)
	int per[LATCH_REPORTS];	// voice bursts delivered at each report
	int other_cc;		// ... of those, bursts whose color code is not the one heard
	int ts_ok, ts_opposite, ts_unknown;	// ... and their slot number against the call's (repeater)
	bool id_known;		// the engine knew both slots, and as the CACH names them, before the first report
	int8_t filter;		// the receive filter at the end
	int8_t lock_before, lock_after;
	uint32_t restarts_cmd;	// receiver restarts for the command reason (configure, a new code) from the latch on
	int ident_bad;		// delivered voice bursts whose index or payload is not that of a report the script sent
	int ident_dup;		// ... or that came twice
	bool seen[LATCH_REPORTS];
	int gate_expected;	// repeater ticks where the locked slot gate must close the next slot, and ...
	int gate_closed;	// ... did
	int gate_open_expected;	// repeater ticks where the receive control must be written open (0x50 and 0x08), and ...
	int gate_open;		// ... was
	int gate_bad;		// ticks where 0x41 differs from the expectation (closed or open the wrong way), any time after
				// acquisition (the first LATCH_ACQ_TICKS ticks, with the CACH running, are not judged)
} lres_t;

#define LATCH_ACQ_TICKS 8	// ticks before 0x41 is judged: the CACH has named the slots by then (checked: id_known)
#define LATCH_WARM_TICKS 16	// CACH ticks before the call, fewer than the idle restart (RX_IDLE_TICKS) that would forget the slots
// A fresh engine on the cc-follow variant files its first bursts under no slot (0) while it learns the color code: at
// most this many, measured; never under the opposite slot. The HR_C6000 profile and a latched engine file none.
#define LATCH_FOLLOW_UNKNOWN_MAX 3	// (also the first bursts after a latch to any code, when the call's code is not the channel's)

// Deliberate faults, to prove the checks can fail
static bool hook_flip_tc;	// the CACH names the slots the wrong way round
static bool hook_drop_reports;	// the chip reports nothing

static void voices_count(uint8_t heard_cc, int8_t call_ts, const uint8_t *seq, int n, lres_t *r, int *out)
{
	int v = 0;

	drain();
	for (int i = 0; i < nev; i++)
		if (evs[i].kind == DMR_EV_BURST_RX && bursts[i].kind == DMR_BURST_VOICE) {
			v++;
			r->other_cc += bursts[i].cc != heard_cc;
			// The burst is one the script sent: its payload says which report (voice_rx is filled with 0x40 + the
			// report's index), and its voice index is that report's number (class 0 numbers A..F are 0x9..0xE)
			int j = bursts[i].payload[0] - 0x40;
			if (j < 0 || j >= n || bursts[i].voice_index != ((seq[j] >> 4) & 7) - 1)
				r->ident_bad++;
			else if (r->seen[j])
				r->ident_dup++;
			else
				r->seen[j] = true;
			if (call_ts != 0) {
				if (bursts[i].ts == call_ts)
					r->ts_ok++;
				else if (bursts[i].ts == 0)
					r->ts_unknown++;
				else
					r->ts_opposite++;
			}
		}
	nev = 0;
	*out = v;
}

// One timeslot interrupt of a repeater: the TC read is that of the slot that just ended, which started at the tick
// before this one (TS2 on even ticks). Returns nothing; judges 0x41 against the slot that starts at the next tick.
// What the script has asked of the modem, independent of the engine's state: the lock requested (0 both slots), whether
// the filter is at any code, and the chip's capability
typedef struct {
	int8_t lock;
	bool any;
	const hrc_chip_t *chip;
} script_t;

static int hook_relock = -1;	// a driver that keeps the old lock: the lock is set again this many reports after the latch

static void cach_tick(uint32_t t, lres_t *r, uint32_t n, const script_t *sc)
{
	uint32_t T = eng.tick + 1;	// the tick this interrupt becomes
	int8_t ended_ts = ((T - 1) & 1) ? 1 : 2;
	bool tc = ended_ts == 2;
	int8_t lock = sc->lock;	// requested by the script, not read back from the engine

	if (hook_flip_tc)
		tc = !tc;
	rd[4][0x52] = tc ? 0x04 : 0x00;
	log_reset();
	ts_at(t);
	if (n < LATCH_ACQ_TICKS)
		return;
	// The interrupt must write 0x41 every tick: 0x00 (closed) for the slot starting at the next tick when it is not the
	// locked one, else the receive control (0x50, plus 0x08 for any color code on a chip that deframes it). No write at
	// all is neither: a driver that stops writing leaves the chip on its last value
	int w = last_write(4, 0x41);
	int8_t next_ts = ((T + 1) & 1) ? 1 : 2;	// the slot starting at the next tick
	bool want = lock != 0 && next_ts != lock;
	int open = 0x50 | (sc->any && sc->chip->cc_any_rx ? 0x08 : 0x00);
	r->gate_expected += want;
	r->gate_closed += want && w == 0x00;
	r->gate_open += !want && w == open;
	r->gate_open_expected += !want;
	r->gate_bad += w != (want ? 0x00 : open);
}

static lres_t latch_mid_call(const uint8_t *seq, int n, int at, uint8_t heard_cc, const hrc_chip_t *chip, const lcfg_t *lc)
{
	lres_t r;
	uint32_t t = 14000000;
	uint32_t ticks = 0;
	uint32_t restarts0 = 0;
	script_t sc = { lc->fresh ? 0 : lc->lock_ts, lc->fresh, chip };

	memset(&r, 0, sizeof(r));
	dev.chip = chip;
	fresh_engine();
	dmr_config_t cfg = { .own_id = 9990001, .cc = 2, .access = DMR_ACCESS_POLITE_CC, .repeater = lc->repeater };
	hrc6000_dmr_configure(&eng, &cfg);
	hrc6000_dmr_set_cc_filter(&eng, lc->fresh ? -1 : 2);
	hrc6000_dmr_rx_lock_slot(&eng, lc->fresh ? 0 : lc->lock_ts);
	if (lc->repeater) {
		for (int k = 0; k < LATCH_WARM_TICKS; k++, t += 30000, ticks++) {	// the CACH names the slots before the call
			cach_tick(t, &r, ticks, &sc);
			drain();	// slot ticks: no call yet, and the queue must not overflow
			nev = 0;
		}
		if ((((eng.tick) & 1) ? 1 : 2) != lc->call_ts) {	// the first report is for the slot that starts at the tick now
			cach_tick(t, &r, ticks++, &sc);
			t += 30000;
			drain();
			nev = 0;
		}
		int ph = (int)(eng.tick & 1);	// the phase take() files the first report under
		r.id_known = eng.phase_ts[ph] == lc->call_ts && eng.phase_ts[ph ^ 1] == 3 - lc->call_ts;
	} else {
		for (int k = 0; k < 4; k++, t += 30000) {	// the restart the channel's code asked for is done before the call
			ts_at(t);
			drain();
			nev = 0;
		}
	}
	restarts0 = eng.st.rs_why[HRC6000_RS_CMD];
	r.lock_before = eng.lock_ts;
	int8_t want_ts = lc->repeater ? lc->call_ts : 0;
	for (int i = 0; i < n; i++) {
		if (i == at) {
			r.voices = 0;	// count from the latch on
			r.other_cc = r.ts_ok = r.ts_opposite = r.ts_unknown = 0;
			restarts0 = eng.st.rs_why[HRC6000_RS_CMD];
			r.lock_before = eng.lock_ts;
			hrc6000_dmr_set_cc_filter(&eng, -1);
			hrc6000_dmr_rx_lock_slot(&eng, 0);
			sc.lock = 0;
			sc.any = true;
			r.lock_after = eng.lock_ts;
		}
		if (hook_relock >= 0 && at >= 0 && i == at + hook_relock)
			hrc6000_dmr_rx_lock_slot(&eng, lc->lock_ts);	// the fault: the old lock comes back (sc still says 0)
		int v = 0;
		if (lc->repeater) {
			cach_tick(t, &r, ticks++, &sc);
			if (!hook_drop_reports) {
				memset(voice_rx, 0x40 + i, sizeof(voice_rx));
				report_at(t + 3500, seq[i], (uint8_t)(heard_cc << 4 | (want_ts == 2 ? 0x04 : 0x00)), 0x01);
			}
			t += 30000;
			cach_tick(t, &r, ticks++, &sc);	// the other slot: no burst
			t += 30000;
		} else {
			ts_at(t);
			if (!hook_drop_reports) {
				memset(voice_rx, 0x40 + i, sizeof(voice_rx));
				report_at(t + 3500, seq[i], (uint8_t)(heard_cc << 4), 0x00);
			}
			t += 60000;
			ts_at(t - 30000);
		}
		voices_count(heard_cc, want_ts, seq, n, &r, &v);
		r.voices += v;
		r.per[i] = v;
	}
	if (eng.st.ev_overflow != 0) {
		printf("  event queue overflow in latch_mid_call: %u dropped\n", (unsigned)eng.st.ev_overflow);
		failures++;
	}
	if (at < 0)
		r.lock_after = eng.lock_ts;
	r.restarts_cmd = eng.st.rs_why[HRC6000_RS_CMD] - restarts0;
	r.filter = eng.cc_filter;
	return r;
}

// Why a case fails, or NULL. late: the latch before report `at`; fresh: Monitor on from the start, fed reports from
// `at`; full: Monitor on from the start, the whole call (the continuous control: its tail from `at` is what a call heard
// all along with Monitor on delivers). The positive controls are independent of the engine's state: a full call must
// deliver most of its reports, whatever the slot, so a chip that reports nothing, or a gate that closes the call's slot,
// cannot pass by comparing zero with zero.
static int tail_of(const lres_t *full, int at)
{
	int tail = 0;

	for (int i = at; i < LATCH_REPORTS; i++)
		tail += full->per[i];
	return tail;
}

static const char *latch_why(const lres_t *late, const lres_t *fresh, const lres_t *full, int at, const lcfg_t *lc,
			     bool follow, uint8_t heard)
{
	int tail = tail_of(full, at);

	if (full->voices < LATCH_REPORTS * 2 / 3)
		return "the continuous Monitor on control delivers too few bursts";
	if (late->voices == 0)
		return "no voice burst after the latch";
	// A fresh replay may deliver nothing only where measured (28 of 280 runs): at zero-based report 13 it is B through
	// F with no voice sync A (20 runs, every case); and on the cc-follow variant of a repeater at report 7 (11 reports,
	// 8 runs) the engine restarts for a color code change once in the warm-up and three times in the replay, because
	// the fixture alternates the receive-code register between a forced zero and the heard code and the variant follows
	// each change, and it delivers none of the 11 reports, the remaining A included. That is a fixture effect, not a
	// measured radio one. Another zero is a silent failure, not a pass
	if (fresh->voices == 0 && !(at == LATCH_REPORTS - 5 || (follow && lc->repeater && at == 7)))
		return "a fresh replay delivered nothing where it should deliver";
	if (lc->repeater && !(late->id_known && fresh->id_known && full->id_known))
		return "the engine did not know both slots before the call";
	if (lc->repeater && (late->ts_opposite || fresh->ts_opposite))
		return "bursts filed under the opposite slot";
	if (lc->repeater && fresh->ts_unknown > (follow ? LATCH_FOLLOW_UNKNOWN_MAX : 0))
		return "a fresh engine filed bursts under no slot beyond its acquisition";
	if (lc->repeater && late->ts_unknown > (follow && heard != 2 ? LATCH_FOLLOW_UNKNOWN_MAX : 0))
		return "bursts filed under no slot after the latch beyond the acquisition";
	if (lc->repeater && late->ts_ok + late->ts_unknown != late->voices)
		return "bursts not all filed under the call's slot";
	if (late->ident_bad || fresh->ident_bad || full->ident_bad)
		return "a delivered voice burst is not one the script sent (index or payload)";
	if (late->ident_dup || fresh->ident_dup || full->ident_dup)
		return "a voice burst was delivered twice";
	if (late->filter != -1)
		return "filter not at any code";
	if (late->lock_after != 0)
		return "slot lock not released";
	if (late->lock_before != lc->lock_ts)
		return "slot lock was not the channel's before";
	if (lc->repeater && lc->lock_ts != 0 && late->gate_expected == 0)
		return "the slot gate was never asked to close a slot";
	if (lc->repeater && lc->lock_ts != 0 && late->gate_closed == 0)
		return "the channel's slot lock closed no slot";
	if (lc->repeater && (late->gate_open_expected == 0 || late->gate_open != late->gate_open_expected ||
			     fresh->gate_open_expected == 0 || fresh->gate_open != fresh->gate_open_expected))
		return "the receive control was not written open on every tick that needs it";
	if (late->gate_bad != 0 || fresh->gate_bad != 0)
		return "0x41 not as the slot gate requires (a slot closed or open on the wrong tick)";
	if (late->restarts_cmd != 0)
		return "the latch restarted the receiver (command)";
	if (late->other_cc != 0 || fresh->other_cc != 0)
		return "color code relabeled";
	if (late->voices < fresh->voices)
		return "fewer voice bursts than a fresh replay";
	if (late->voices < tail)
		return "fewer voice bursts than the same call heard all along with Monitor on";
	return NULL;
}

static const char *const lat_chip[2] = { "HR_C6000", "cc-follow variant" };

// Monitor latched at any point of a call in progress must hear what a call heard all along with Monitor on hears from
// there, and at least what a radio that tuned in at that point with Monitor already on hears (a fresh engine, unlocked
// from the start, fed the rest of the reports). See latch_why for the rest.
static void test_monitor_latch_mid_call(void)
{
	static const uint8_t sf[] = { 0x91, 0xA0, 0xB0, 0xC0, 0xD0, 0xE0 };
	uint8_t seq[LATCH_REPORTS];
	const hrc_chip_t *c6 = dev.chip;
	hrc_chip_t c5 = *c6;
	const hrc_chip_t *chips[2] = { c6, &c5 };
	static const lcfg_t cases[] = {
		{ false, 0, 0, false },	// simplex
		{ true, 1, 1, false },	// repeater: the call on the channel's slot
		{ true, 2, 2, false },
		{ true, 1, 2, false },	// repeater: the call on the other slot (only Monitor hears it)
		{ true, 2, 1, false },
	};
	int bad = 0, fresh_zero = 0, runs = 0;

	c5.cc_any_rx = false;
	for (int k = 0; k < 3; k++)
		memcpy(&seq[k * 6], sf, 6);
	for (size_t k = 0; k < sizeof(cases) / sizeof(cases[0]); k++)
		for (int c = 0; c < 2; c++)
			for (int heard = 2; heard <= 5; heard += 3) {
				lcfg_t fc = cases[k];
				fc.fresh = true;
				lres_t full = latch_mid_call(seq, LATCH_REPORTS, -1, (uint8_t)heard, chips[c], &fc);
				for (int at = 0; at < 14; at++) {
					const lcfg_t *lc = &cases[k];
					lres_t late = latch_mid_call(seq, LATCH_REPORTS, at, (uint8_t)heard, chips[c], lc);
					lres_t fresh = latch_mid_call(&seq[at], LATCH_REPORTS - at, -1, (uint8_t)heard, chips[c], &fc);
					const char *why = latch_why(&late, &fresh, &full, at, lc, c == 1, (uint8_t)heard);
					runs++;
					// The zero fresh replays are the measured, listed ones (latch_why); the continuous control
					// carries the bound there
					fresh_zero += fresh.voices == 0;
					if (getenv("MON_DUMP"))
						printf("  %s lock TS%d call TS%d %s call cc%d latch before report %2d: from there %2d (fresh %2d, continuous tail %2d) ts ok/opposite/unknown %d/%d/%d (fresh %d/%d/%d) gate %d/%d\n",
						       lc->repeater ? "repeater" : "simplex ", lc->lock_ts, lc->call_ts, lat_chip[c], heard, at,
						       late.voices, fresh.voices, tail_of(&full, at), late.ts_ok, late.ts_opposite,
						       late.ts_unknown, fresh.ts_ok, fresh.ts_opposite, fresh.ts_unknown, late.gate_closed,
						       late.gate_expected);
					if (why != NULL) {
						printf("  REPRO (driver latch): %s lock TS%d call TS%d %s call cc%d latch before report %d: %s (%d, fresh %d)\n",
						       lc->repeater ? "repeater" : "simplex", lc->lock_ts, lc->call_ts, lat_chip[c], heard, at,
						       why, late.voices, fresh.voices);
						bad++;
					}
				}
			}
	if (getenv("MON_DUMP"))
		printf("  latch runs %d, fresh replays that deliver nothing %d\n", runs, fresh_zero);
	CHECK(bad == 0);

	// The checks must be able to fail. A CACH that names the slots the wrong way round, and a chip that reports
	// nothing, must each be flagged on a repeater case that passes without the fault
	{
		lcfg_t lc = { true, 1, 1, false }, fc = { true, 1, 1, true };
		lres_t full, late, fresh;
		const char *flip, *dropped, *clean, *opposite, *gate, *fresh_silent, *open_missing, *ident, *relock0, *relock3;

		full = latch_mid_call(seq, LATCH_REPORTS, -1, 2, c6, &fc);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		fresh = latch_mid_call(&seq[3], LATCH_REPORTS - 3, -1, 2, c6, &fc);
		clean = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_flip_tc = true;
		full = latch_mid_call(seq, LATCH_REPORTS, -1, 2, c6, &fc);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		fresh = latch_mid_call(&seq[3], LATCH_REPORTS - 3, -1, 2, c6, &fc);
		flip = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_flip_tc = false;
		hook_drop_reports = true;
		full = latch_mid_call(seq, LATCH_REPORTS, -1, 2, c6, &fc);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		fresh = latch_mid_call(&seq[3], LATCH_REPORTS - 3, -1, 2, c6, &fc);
		dropped = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_drop_reports = false;
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		fresh = latch_mid_call(&seq[3], LATCH_REPORTS - 3, -1, 2, c6, &fc);
		full = latch_mid_call(seq, LATCH_REPORTS, -1, 2, c6, &fc);
		late.ts_opposite = 1;	// a burst filed under the opposite slot
		opposite = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		late.gate_bad = 1;	// a slot closed on the wrong tick
		gate = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		late.gate_open = 0;	// no receive control written on the ticks that need it
		open_missing = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		late.ident_bad = 1;	// a burst that is not one the script sent
		ident = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_relock = 0;	// the old lock comes back at the latch (a driver that ignores the unlock)
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		relock0 = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_relock = 3;	// ... or three reports later: closed writes on later ticks must fail too
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		relock3 = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		hook_relock = -1;
		late = latch_mid_call(seq, LATCH_REPORTS, 3, 2, c6, &lc);
		fresh.voices = 0;	// a replay that silently delivers nothing
		fresh_silent = latch_why(&late, &fresh, &full, 3, &lc, false, 2);
		if (getenv("MON_DUMP"))
			printf("  deliberate faults: clean '%s', CACH wrong way round '%s', silent chip '%s', opposite slot '%s', gate '%s', silent fresh '%s', no open write '%s', foreign burst '%s', old lock back at the latch '%s', three reports later '%s'\n",
			       clean ? clean : "-", flip ? flip : "-", dropped ? dropped : "-", opposite ? opposite : "-",
			       gate ? gate : "-", fresh_silent ? fresh_silent : "-", open_missing ? open_missing : "-", ident ? ident : "-", relock0 ? relock0 : "-",
			       relock3 ? relock3 : "-");
		CHECK(clean == NULL);
		CHECK(flip != NULL);
		CHECK(dropped != NULL);
		CHECK(opposite != NULL);
		CHECK(gate != NULL);
		CHECK(fresh_silent != NULL);
		CHECK(open_missing != NULL);
		CHECK(ident != NULL);
		CHECK(relock0 != NULL);
		CHECK(relock3 != NULL);
	}
	dev.chip = c6;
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
