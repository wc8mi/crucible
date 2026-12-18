// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Scenario simulation of digital monitor (Settings > Talk > Monitor by default) against a DMR call already in
// progress ("late entry"): the whole radio core (radio_sm, scan, dmr_call) on radioCoreTest's fake board, with a
// scripted air. Reports nostar7774's RT3S case: Monitor On must hear every call Monitor Off hears.
//
// Run: make -C tests/host radioMonitorScenarioTest && tests/host/radioMonitorScenarioTest
// Docs: docs/dev/monitor-scenarios.md
//
// radioCoreTest.c is taken whole for its fake board (main renamed); this file adds the scenarios and its own main.
#define main rct_main
#include "radioCoreTest.c"
#undef main

// ---- the modem as a family ----
// A modem decides before the stack sees a burst: the color code filter (set_cc_filter) and, on a repeater, the slot
// lock (rx_lock_slot). MODEM_FULL is every modem that honors both (HR_C6000 with cc_any_rx, HR_C7000, the STM32F4
// radios' modem). MODEM_FOLLOW is the HR_C5000 kind, which deframes only one color code at a time and follows the
// last heard (drivers/modem/hrc_common/hrc6000_dmr.c, cc_follow): its driver is exercised in hrc6000DmrTest.
typedef enum { MODEM_FULL, MODEM_FOLLOW, MODEM_N } modem_family_t;
static const char *const family_name[MODEM_N] = { "full-filter", "cc-follow" };
static modem_family_t family;
static int8_t follow_cc = -1;	// MODEM_FOLLOW: the code the chip deframes now

// What the modem passes to the stack
static bool modem_passes(const dmr_burst_t *b)
{
	if (sim.cc_filter >= 0 && b->cc != (uint8_t)sim.cc_filter)
		return false;
	if (sim.locked_ts > 0 && b->ts != 0 && b->ts != sim.locked_ts)
		return false;
	if (family == MODEM_FOLLOW && sim.cc_filter < 0) {
		// Any code asked for: the chip stays on the code it had and follows another only after two bursts of it
		static int8_t cand = -1;
		static int hits;

		if (follow_cc < 0)
			follow_cc = (int8_t)b->cc;
		if (b->cc != (uint8_t)follow_cc) {
			hits = cand == (int8_t)b->cc ? hits + 1 : 1;
			cand = (int8_t)b->cc;
			if (hits < 2)
				return false;
			follow_cc = (int8_t)b->cc;
		}
	} else if (sim.cc_filter >= 0) {
		follow_cc = sim.cc_filter;
	}
	return true;
}

static void air_rx(dmr_burst_t *b)
{
	if (modem_passes(b))
		sim_rx(b);
}

// ---- the signal ----
typedef enum {
	ENTRY_HEADER,		// the call's header heard (not late: the receiver was there at the start)
	ENTRY_EMB_LC,		// header missed; voice F carries the embedded LC (the modem assembled it)
	ENTRY_SYNC_ONLY,	// header missed, no LC reaches the stack: voice sync and frames only
	ENTRY_N
} entry_t;
static const char *const entry_name[ENTRY_N] = { "header", "emb-lc", "sync-only" };

typedef struct {
	uint8_t cc, ts;
	uint32_t tg;
	bool bs;		// the repeater's BS sync, else the portable's MS sync
	entry_t entry;
} air_sig_t;

// One burst of the call at tick n (60 ms each: one voice burst per slot of ours at 30 ms slots, as the radioCoreTest does)
static void air_burst(const air_sig_t *s, unsigned n, bool header_first)
{
	uint8_t lc[9];
	dmr_burst_t b;

	mk_lc(lc, true, s->tg, 9991234);
	if (header_first && s->entry == ENTRY_HEADER && n < 3) {
		memset(&b, 0, sizeof(b));
		b.kind = DMR_BURST_VOICE_LC_HEADER;
		b.sync = s->bs ? DMR_SYNC_BS : DMR_SYNC_MS;
		b.cc = s->cc;
		b.ts = s->ts;
		b.crc_ok = b.in_step = true;
		b.len = 12;
		dmr_lc_encode_full(lc, DMR_RS_MASK_VOICE_HEADER, b.payload);
		air_rx(&b);
		return;
	}
	unsigned k = header_first && s->entry == ENTRY_HEADER ? n - 3 : n;
	unsigned idx = k % 6;

	memset(&b, 0, sizeof(b));
	b.kind = DMR_BURST_VOICE;
	b.voice_index = (uint8_t)idx;
	b.sync = idx == 0 ? (s->bs ? DMR_SYNC_BS : DMR_SYNC_MS) : DMR_SYNC_NONE;
	b.cc = s->cc;
	b.ts = s->ts;
	b.crc_ok = b.in_step = true;
	b.rssi_dbm = burst_rssi;
	b.len = 27;
	for (int f = 0; f < 3; f++)
		memcpy(&b.payload[f * 9], dmr_ambe_silence, 9);
	if (idx == 5 && s->entry != ENTRY_SYNC_ONLY) {
		b.lc_valid = true;
		memcpy(b.lc, lc, 9);
	}
	air_rx(&b);
}

// A noise "call": the receiver false-synced. A BS idle burst of color code 0 (and a header to a nonsense target)
static void air_noise(unsigned n)
{
	dmr_burst_t b;

	memset(&b, 0, sizeof(b));
	b.crc_ok = b.in_step = true;
	b.cc = 0;
	b.sync = DMR_SYNC_BS;
	if (n % 4 == 0) {
		uint8_t lc[9];

		mk_lc(lc, true, 7, 1);
		b.kind = DMR_BURST_VOICE_LC_HEADER;
		b.len = 12;
		dmr_lc_encode_full(lc, DMR_RS_MASK_VOICE_HEADER, b.payload);
	} else {
		b.kind = DMR_BURST_IDLE;
		b.len = 12;
	}
	air_rx(&b);
}

// ---- Monitor ----
typedef enum {
	MON_OFF,		// Monitor by default off, no latch
	MON_KEY,		// the Monitor key's latch, set before the channel is reached
	MON_DEFAULT,		// Monitor by default On: the UI latches a tick after each channel select (hear_all_tick)
	MON_N
} mon_t;
static const char *const mon_name[MON_N] = { "off", "key", "default" };

// The result of one scenario
typedef struct {
	bool played;		// the call played (RDMR_RX, not RX_OTHER)
	bool shown;		// seen as a call at all
	uint32_t at_ms;		// first play, from the first burst the radio could hear
} res_t;

static void note_res(res_t *r, uint32_t t)
{
	const radio_dmr_view_t *d = &sm.view.dmr;

	if (d->state == RDMR_RX_OTHER || d->state == RDMR_RX)
		r->shown = true;
	if (d->state == RDMR_RX && !r->played) {
		r->played = true;
		r->at_ms = t;
	}
}

// Parked: the radio is on channel 1 (FM), the call starts, the user selects the DMR channel (4) mid-call
static res_t run_parked(modem_family_t fam, mon_t mon, bool rmo, const air_sig_t *s, bool noise_first)
{
	res_t r = { 0 };
	unsigned n = 0, noise_n = 0;
	bool latched = false;

	family = fam;
	follow_cc = -1;
	setup_codeplug();
	codec_present = true;
	start();
	if (rmo)
		chans[4].tx_hz = chans[4].rx_hz + 5000000;
	if (mon == MON_KEY)
		req(RREQ_DMR_HEAR_ALL, 1);	// on FM it waits for the digital channel (the view shows it there)
	run(100);
	req(RREQ_ZONE_POS, 3);			// the DMR channel, TG 201 its target, listen list 1 (TG 9)
	uint32_t t_sel = now;
	if (noise_first) {
		for (; noise_n < 12; noise_n++) {
			air_noise(noise_n);
			run(60);
		}
	}
	for (uint32_t t = 0; t < 8000; t += 60) {
		if (mon == MON_DEFAULT && !latched && now - t_sel >= 100) {
			latched = true;
			req(RREQ_DMR_HEAR_ALL, 1);
		}
		bool header = false;	// the call began before the channel was selected
		air_burst(s, n++, header);
		run(60);
		note_res(&r, t);
	}
	req(RREQ_DMR_HEAR_ALL, 0);
	return r;
}

// Scan: zone Local (FM, FM, P25, DMR, NXDN, all on one frequency) scanned from position 0, the call on air at the
// DMR channel's frequency throughout. Monitor by default asks for the latch once at the scan's start (hear_all_tick)
static res_t run_scan(modem_family_t fam, mon_t mon, bool rmo, const air_sig_t *s, bool noise_first, uint16_t *held)
{
	const uint32_t hz = 446100000;
	res_t r = { 0 };
	unsigned n = 0, noise_n = 0;

	family = fam;
	follow_cc = -1;
	setup_codeplug();
	add(2, "Mixed FM", hz, RADIO_MODE_FM, false, CODEPLUG_POWER_DEFAULT);
#if CONFIG_P25
	add(3, "Mixed P25", hz, RADIO_MODE_P25, false, 2);
#endif
	chans[4].rx_hz = chans[4].tx_hz = hz;
	if (rmo)
		chans[4].tx_hz = hz + 5000000;
#if CONFIG_NXDN
	add(5, "Mixed NXDN", hz, RADIO_MODE_NXDN, false, 2);
#endif
	codec_present = true;
	start();
#if CONFIG_P25
	p25_defaults();
#endif
#if CONFIG_NXDN
	nxdn_defaults();
#endif
	req(RREQ_ZONE_POS, 0);
	if (mon != MON_OFF)
		req(RREQ_DMR_HEAR_ALL, 1);
	req(RREQ_SCAN, RSCAN_ZONE);
	*held = 0;
	for (uint32_t t = 0; t < 12000; t += 60) {
		bool here = hw.rx_hz == hz && sm.view.ch.mode == RADIO_MODE_DMR;

		if (here) {
			if (noise_first && noise_n < 12)
				air_noise(noise_n++);
			else
				air_burst(s, n++, false);
		}
		run(60);
		note_res(&r, t);
		if (sm.view.scan_phase == SCAN_PH_HOLD && sm.view.channel_number == 4)
			(*held)++;
	}
	req(RREQ_SCAN, RSCAN_STOP);
	run(200);
	req(RREQ_DMR_HEAR_ALL, 0);
	return r;
}


static int mon_fail;
static unsigned scenarios, dual_ts1_lost;

// ---- a repeater busy on both slots ----
// TS1 carries the channel's talkgroup (201), TS2 another one (3100), both already in progress. Each burst carries the
// modem's slot counter (sim_rx_at), TS1 on even slots, TS2 on odd. Returns which talkgroups played, in order
static uint32_t slot_ctr = 1000;

static void dual_burst(uint8_t ts, uint32_t tg, unsigned k)
{
	uint8_t lc[9];
	dmr_burst_t b;
	unsigned idx = k % 6;

	mk_lc(lc, true, tg, ts == 1 ? 9991234 : 9995678);
	memset(&b, 0, sizeof(b));
	b.kind = DMR_BURST_VOICE;
	b.voice_index = (uint8_t)idx;
	b.sync = idx == 0 ? DMR_SYNC_BS : DMR_SYNC_NONE;
	b.cc = 2;
	b.ts = ts;
	b.crc_ok = b.in_step = true;
	b.rssi_dbm = burst_rssi;
	b.len = 27;
	for (int f = 0; f < 3; f++)
		memcpy(&b.payload[f * 9], dmr_ambe_silence, 9);
	if (idx == 5) {
		b.lc_valid = true;
		memcpy(b.lc, lc, 9);
	}
	if (modem_passes(&b))
		sim_rx_at(&b, slot_ctr);
}

typedef struct {
	bool ts1_played, ts2_played, any_played;
} dual_res_t;

static dual_res_t run_dual(modem_family_t fam, mon_t mon, bool ts2_first)
{
	dual_res_t r = { 0 };
	bool latched = false;

	family = fam;
	follow_cc = -1;
	setup_codeplug();
	codec_present = true;
	start();
	chans[4].tx_hz = chans[4].rx_hz + 5000000;
	run(100);
	req(RREQ_ZONE_POS, 3);
	uint32_t t_sel = now;
	for (unsigned k = 0; k < 160; k++) {
		if (mon == MON_DEFAULT && !latched && now - t_sel >= 100) {
			latched = true;
			req(RREQ_DMR_HEAR_ALL, 1);
		}
		// The older call's burst goes first in the slot pair
		if (ts2_first) {
			dual_burst(2, 3100, k);
			slot_ctr++;
			run(30);
			dual_burst(1, 201, k);
			slot_ctr++;
			run(30);
		} else {
			dual_burst(1, 201, k);
			slot_ctr++;
			run(30);
			dual_burst(2, 3100, k);
			slot_ctr++;
			run(30);
		}
		const radio_dmr_view_t *d = &sm.view.dmr;

		if (d->state == RDMR_RX) {
			r.any_played = true;
			r.ts1_played |= d->call.dst == 201;
			r.ts2_played |= d->call.dst == 3100;
		}
	}
	return r;
}

static void test_monitor_dual_slot(void)
{
	for (int fam = 0; fam < MODEM_N; fam++) {
		for (int first = 0; first < 2; first++) {
			dual_res_t off = run_dual((modem_family_t)fam, MON_OFF, first);
			dual_res_t def = run_dual((modem_family_t)fam, MON_DEFAULT, first);

			printf("  dual-slot repeater, %s, %s call first: monitor off plays TS1 %d TS2 %d; default plays TS1 %d TS2 %d\n",
			       family_name[fam], first ? "TS2" : "TS1", off.ts1_played, off.ts2_played, def.ts1_played,
			       def.ts2_played);
			CHECK(off.ts1_played && !off.ts2_played);	// the slot lock: only the channel's slot
			if (!def.any_played) {
				printf("  REPRO (dual slot): monitor default plays neither call\n");
				mon_fail++;
			}
			// The call on the channel's own slot must not be lost to one on the other slot
			if (off.ts1_played && !def.ts1_played) {
				printf("  NOTE (dual slot): monitor default does not play the channel's own TS1 call\n");
				dual_ts1_lost++;
			}
		}
	}
}

// ---- the matrix ----
static void test_monitor_matrix(void)
{
	static const uint8_t ccs[] = { 2, 5 };
	static const uint8_t tss[] = { 1, 2 };
	static const uint32_t tgs[] = { 201, 9, 3100 };	// the target, in the listen list, in neither
	unsigned plays_off = 0, plays_on = 0;

	for (int fam = 0; fam < MODEM_N; fam++)
	for (int topo = 0; topo < 2; topo++)		// 0 simplex, 1 repeater (BS sync, TX offset)
	for (unsigned ci = 0; ci < sizeof(ccs); ci++)
	for (unsigned ti = 0; ti < sizeof(tss); ti++)
	for (unsigned gi = 0; gi < sizeof(tgs) / sizeof(tgs[0]); gi++)
	for (int e = 0; e < ENTRY_N; e++)
	for (int ctx = 0; ctx < 2; ctx++) {		// 0 parked, 1 scanning
		air_sig_t s = { .cc = ccs[ci], .ts = tss[ti], .tg = tgs[gi], .bs = topo == 1, .entry = (entry_t)e };
		res_t off, on[MON_N];
		uint16_t held = 0;

		for (int m = 0; m < MON_N; m++) {
			uint16_t h;
			res_t r = ctx == 0 ? run_parked((modem_family_t)fam, (mon_t)m, topo == 1, &s, false) :
					     run_scan((modem_family_t)fam, (mon_t)m, topo == 1, &s, false, &h);
			if (m == MON_OFF) {
				off = r;
				held = ctx == 1 ? h : 0;
			}
			on[m] = r;
			scenarios++;
		}
		if (getenv("MON_DUMP"))
			printf("  %s %s cc%u ts%u tg%u %-5s %-9s off=%d key=%d def=%d\n", family_name[fam], topo ? "rpt" : "smp", s.cc, s.ts,
			       (unsigned)s.tg, ctx ? "scan" : "park", entry_name[e], off.played, on[MON_KEY].played, on[MON_DEFAULT].played);
		plays_off += off.played;
		plays_on += on[MON_DEFAULT].played;
		(void)held;
		for (int m = MON_KEY; m < MON_N; m++) {
			// The invariant of nostar7774's report: what plays with Monitor off plays with it on
			bool bad = off.played && !on[m].played;
			if (bad) {
				printf("  REPRO: %s %s cc%u ts%u tg%u %s entry=%s %s: monitor off plays, monitor %s does not\n",
				       family_name[fam], topo ? "repeater" : "simplex", s.cc, s.ts, (unsigned)s.tg,
				       ctx ? "scan" : "parked", entry_name[e], "", mon_name[m]);
				mon_fail++;
			}
		}
	}
	printf("# monitor matrix: %u scenario runs; plays: monitor off %u, monitor default %u of %u combinations\n",
	       scenarios, plays_off, plays_on, scenarios / MON_N);
	CHECK(mon_fail == 0);
}

// Absolute expectations: the plain cases the matrix cannot know
static void test_monitor_expected(void)
{
	for (int fam = 0; fam < MODEM_N; fam++) {
		for (int topo = 0; topo < 2; topo++) {
			air_sig_t own = { .cc = 2, .ts = 1, .tg = 201, .bs = topo == 1, .entry = ENTRY_EMB_LC };
			air_sig_t other_cc = own, other_tg = own;

			other_cc.cc = 5;
			other_tg.tg = 3100;
			res_t r;

			r = run_parked((modem_family_t)fam, MON_OFF, topo, &own, false);
			CHECK(r.played);		// late entry on our channel's call, no monitor
			r = run_parked((modem_family_t)fam, MON_DEFAULT, topo, &own, false);
			CHECK(r.played);		// the same with Monitor by default
			r = run_parked((modem_family_t)fam, MON_OFF, topo, &other_cc, false);
			CHECK(!r.played);		// another color code: ignored with Monitor off
			r = run_parked((modem_family_t)fam, MON_DEFAULT, topo, &other_cc, false);
			CHECK(r.played);		// heard with it on
			r = run_parked((modem_family_t)fam, MON_OFF, topo, &other_tg, false);
			CHECK(!r.played);		// a talkgroup we don't listen to
			r = run_parked((modem_family_t)fam, MON_DEFAULT, topo, &other_tg, false);
			CHECK(r.played);
		}
	}
}

// A false call at noise (BS idle, color code 0, a header to nonsense) first, then the real late entry
static void test_monitor_noise_first(void)
{
	for (int fam = 0; fam < MODEM_N; fam++) {
		for (int topo = 0; topo < 2; topo++) {
			for (int e = 0; e < ENTRY_N; e++) {
				air_sig_t s = { .cc = 2, .ts = 1, .tg = 201, .bs = topo == 1, .entry = (entry_t)e };
				uint16_t h;
				res_t off = run_parked((modem_family_t)fam, MON_OFF, topo, &s, true);
				res_t on = run_parked((modem_family_t)fam, MON_DEFAULT, topo, &s, true);
				res_t son = run_scan((modem_family_t)fam, MON_DEFAULT, topo, &s, true, &h);

				if (off.played && !on.played) {
					printf("  REPRO (noise first): %s %s entry=%s: off plays, default does not\n",
					       family_name[fam], topo ? "repeater" : "simplex", entry_name[e]);
					mon_fail++;
				}
				if (off.played && !son.played) {
					printf("  REPRO (noise first, scan): %s %s entry=%s: off plays, scan with monitor does not\n",
					       family_name[fam], topo ? "repeater" : "simplex", entry_name[e]);
					mon_fail++;
				}
			}
		}
	}
	CHECK(mon_fail == 0);
}

int main(void)
{
	test_monitor_expected();
	test_monitor_matrix();
	test_monitor_noise_first();
	test_monitor_dual_slot();
	printf("# radioMonitorScenarioTest: %d checks, %s\n", checks, failures || mon_fail ? "FAILED" : "PASSED");
	return failures != 0 || mon_fail != 0;
}
