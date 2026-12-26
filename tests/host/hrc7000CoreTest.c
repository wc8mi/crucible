// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The production radio core (radio_sm_poll, radio_sm_tick, air_key, air_poll_tx,
// air_tick) from the tree's own radioCoreTest.c fixture, with board.air = the production HR_C7000 provider, glue and RF
// task (bridge.c over fakes), and the board's TX entry / TX off / tune / mode hooks reaching the platform model.
#define main rct_main
#include "radioCoreTest.c"
#undef main

extern unsigned plat_v[8];
extern const char *plat_vname[8];
extern const hal_air_t *plat_air(void);
extern void plat_reset(void), plat_set_immediate(bool), plat_set_wedged(bool), plat_inject(void (*)(void)), plat_tx_off(void),
	plat_rx(void), plat_set_mode(bool), plat_clear_pa(void), plat_tap_stop(void), plat_ms(uint32_t, bool);
extern bool plat_wedged(void), plat_tx_entry(void), plat_pa_cut(void), plat_keyed(void), plat_b_tx(void), plat_rf_busy(void),
	plat_copy(void), plat_tap_raw(void), plat_tap_on(void), plat_ready(void), plat_inject_pending(void);
extern uint16_t plat_reg43(void);
extern unsigned plat_on_calls(void);

static bool (*orig_tx)(uint32_t, radio_bw_t, uint8_t, const subtone_t *);
static void (*orig_tx_off)(void);
static bool (*orig_rx)(uint32_t, radio_bw_t, const subtone_t *);
static void (*orig_set_mode)(radio_mode_t);
static unsigned entry_count, entry_busy;
static bool h_tx(uint32_t hz, radio_bw_t bw, uint8_t p, const subtone_t *t)
{
	entry_count++;
	if (plat_tx_entry()) {
		entry_busy++;
	}
	return orig_tx(hz, bw, p, t);
}
static void h_tx_off(void) { plat_tx_off(); orig_tx_off(); }
static bool h_rx(uint32_t hz, radio_bw_t bw, const subtone_t *t) { plat_rx(); return orig_rx(hz, bw, t); }
static void h_set_mode(radio_mode_t m) { plat_set_mode(m == RADIO_MODE_DMR); orig_set_mode(m); }

static void run_hrc(uint32_t ms)	// run() with the platform's time and slot edges in place of the fake air
{
	for (uint32_t t = 0; t < ms; t += 5) {
		now += 5;
		bool edge = now % 30 == 0;
		plat_ms(now, edge);
		if (edge) {
			sim_slot();
		}
		if (aud.feed && aud.started && aud.cb != NULL && now % 20 == 0) {
			static const int16_t mic[AUDIO_BLOCK_SAMPLES];
			int16_t spk[AUDIO_BLOCK_SAMPLES];
			aud.cb(aud.mic != NULL ? aud.mic : mic, spk, aud.ctx);
		}
		if (now % RADIO_TICK_MS == 0) {
			radio_sm_tick(&sm, now);
		}
		if (now % RADIO_POLL_MS == 0) {
			radio_sm_poll(&sm, now);
		}
	}
}

static const char *scen;
static int scen_fail;
static unsigned violations[8];
#define SCHECK(c) do { checks++; if (!(c)) { printf("  FAIL [%s] %d: %s\n", scen, __LINE__, #c); scen_fail++; failures++; } } while (0)

static void scen_start(const char *name, uint8_t tot)
{
	scen = name;
	if (orig_tx == NULL) {
		orig_tx = fake_radio.tx;
		orig_tx_off = fake_radio.tx_off;
		orig_rx = fake_radio.rx;
		orig_set_mode = fake_radio.set_mode;
	}
	memset(plat_v, 0, sizeof plat_v);
	plat_reset();
	setup_codeplug_p25();
	chans[3].tot_s = tot;
	board.air = plat_air();
	fake_radio.tx = h_tx;
	fake_radio.tx_off = h_tx_off;
	fake_radio.rx = h_rx;
	fake_radio.set_mode = h_set_mode;
	start();
	p25_defaults();
	aud.feed = true;
	entry_count = entry_busy = 0;
	plat_set_immediate(true);
	req(RREQ_ZONE_POS, 2);
	run_hrc(300);
}
static void scen_end(void)
{
	plat_set_wedged(false);
	run_hrc(1200);
	for (int i = 0; i < 6; i++) {
		violations[i] += plat_v[i];
		if (plat_v[i]) {
			printf("  [%s] %s: %u\n", scen, plat_vname[i], plat_v[i]);
		}
	}
	printf("%-44s entries=%u busy-entries=%u %s\n", scen, entry_count, entry_busy, scen_fail ? "FAILED" : "ok");
	scen_fail = 0;
	req(RREQ_PTT, 0);
	run_hrc(50);
}
static void press_release(uint32_t hold) { req(RREQ_PTT, 1); run_hrc(hold); req(RREQ_PTT, 0); }

static void act_tap(void) { (void)plat_tap_raw(); }
static void act_release_retune(void) { req(RREQ_PTT, 0); req(RREQ_ZONE_POS, 0); }
static void act_release(void) { req(RREQ_PTT, 0); }
static void act_press_again(void) { req(RREQ_PTT, 0); req(RREQ_PTT, 1); }
static void act_retune_back(void) { req(RREQ_ZONE_POS, 0); req(RREQ_ZONE_POS, 2); }

static void scen_all(void)
{
	// 1 smoke
	scen_start("1 PTT, release, TX_DONE", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	SCHECK(sm.view.state == RS_TX && plat_keyed() && plat_b_tx());
	req(RREQ_PTT, 0);
	run_hrc(1500);
	SCHECK(sm.view.state == RS_IDLE && !plat_keyed() && !plat_b_tx() && plat_pa_cut() && !plat_rf_busy());
	SCHECK(plat_copy() && plat_reg43() == 0x3028);
	scen_end();

	// 2 fresh press at once after the release (the TX_DONE not yet delivered)
	scen_start("2 fresh press during the TX end", 0);
	press_release(400);
	run_hrc(20);
	req(RREQ_PTT, 1);
	run_hrc(2000);
	SCHECK(sm.view.state == RS_TX || sm.view.state == RS_TX_DENIED || sm.view.state == RS_IDLE);
	req(RREQ_PTT, 0);
	run_hrc(2000);
	SCHECK(sm.view.state == RS_IDLE && !plat_keyed() && plat_copy());
	scen_end();

	// 3 press after press, many times, both with the RF task running and with it delayed
	for (int delayed = 0; delayed < 2; delayed++) {
		scen_start(delayed ? "3b repeated presses, RF task not preempting" : "3a repeated presses", 0);
		plat_set_immediate(!delayed);
		for (int i = 0; i < 6; i++) {
			req(RREQ_PTT, 1);
			run_hrc(190 + 10 * i);
			req(RREQ_PTT, 0);
			run_hrc(10 + 30 * i);
		}
		plat_set_immediate(true);
		run_hrc(2000);
		SCHECK(sm.view.state == RS_IDLE && !plat_keyed() && plat_copy());
		scen_end();
	}

	// 4 the RF task wedged at the end: the provider stays busy; the press waits, then is refused, never keyed
	scen_start("4 busy provider: deferral, expiry", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(300);
	unsigned e0 = entry_count;
	req(RREQ_PTT, 1);
	run_hrc(300);
	SCHECK(entry_count == e0 && !plat_ready());		// the press waits: no board entry while the RF-off is unconfirmed
	run_hrc(1000);
	SCHECK(entry_count == e0 && !plat_keyed() && sm.view.state == RS_TX_DENIED && sm.view.tx_deny == TXDENY_REFUSED);	// expired: refused, never keyed
	req(RREQ_PTT, 0);
	plat_set_wedged(false);
	run_hrc(1500);
	SCHECK(sm.view.state == RS_IDLE && !plat_keyed() && plat_copy());
	// and the next press keys normally
	req(RREQ_PTT, 1);
	run_hrc(600);
	SCHECK(sm.view.state == RS_TX && plat_keyed());
	scen_end();

	// 5 deferral that ends: the RF task catches up inside 500 ms and the press keys
	scen_start("5 deferral then key", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(200);
	req(RREQ_PTT, 1);
	run_hrc(100);
	plat_set_wedged(false);
	run_hrc(800);
	SCHECK(sm.view.state == RS_TX || sm.view.state == RS_IDLE || sm.view.state == RS_TX_DENIED);
	req(RREQ_PTT, 0);
	run_hrc(1500);
	SCHECK(sm.view.state == RS_IDLE && !plat_keyed());
	scen_end();

	// 6 cancellation: PTT let go while deferred
	scen_start("6 cancel by release", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(200);
	req(RREQ_PTT, 1);
	run_hrc(100);
	req(RREQ_PTT, 0);
	plat_set_wedged(false);
	run_hrc(1500);
	SCHECK(sm.view.state == RS_IDLE && !plat_keyed() && !plat_b_tx());
	scen_end();

	// 7 cancellation: retune (zone position) while deferred, then back
	scen_start("7 cancel by retune", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(200);
	req(RREQ_PTT, 1);
	run_hrc(100);
	req(RREQ_ZONE_POS, 0);			// an FM channel: mode change, the digital mode left
	run_hrc(100);
	plat_set_wedged(false);
	run_hrc(300);
	req(RREQ_PTT, 0);
	run_hrc(300);
	req(RREQ_ZONE_POS, 2);			// back to P25: the mode reentry
	run_hrc(1000);
	SCHECK(!plat_keyed() && !plat_b_tx() && plat_reg43() == 0x3028 && plat_copy());
	scen_end();

	// 8 timeout: the PA is cut by the board's own TX off even with the RF task wedged
	scen_start("8 time-out, RF task wedged", 2);
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	plat_clear_pa();
	run_hrc(2500);
	SCHECK(plat_pa_cut());
	SCHECK(sm.view.state == RS_TX_DENIED || sm.view.state == RS_IDLE || sm.view.state == RS_RX);
	req(RREQ_PTT, 0);
	plat_set_wedged(false);
	run_hrc(1500);
	SCHECK(!plat_keyed() && !plat_b_tx() && plat_copy());
	// the next press after the time-out
	req(RREQ_PTT, 1);
	run_hrc(600);
	SCHECK(sm.view.state == RS_TX && plat_keyed());
	scen_end();

	// 9 mode reentry: leave and come back, with and without a transmission before
	for (int pre = 0; pre < 2; pre++) {
		scen_start(pre ? "9b mode reentry after a transmission" : "9a mode reentry", 0);
		if (pre) {
			press_release(400);
			run_hrc(60);
		}
		req(RREQ_ZONE_POS, 0);
		run_hrc(100);
		req(RREQ_ZONE_POS, 2);
		run_hrc(1000);
		SCHECK(plat_copy() && plat_reg43() == 0x3028 && !plat_keyed());
		scen_end();
	}

	// 10 the key-up in flight: another context acts inside the RF task's timed wait (RF chip keyed, PA points not done)
	static void (*const acts[])(void) = { act_tap, act_release_retune, act_release, act_press_again, act_retune_back };
	static const char *const names[] = { "10a raw tap in the key-up", "10b release and retune in the key-up",
		"10c release in the key-up", "10d release and press in the key-up", "10e retune away and back in the key-up" };
	for (int k = 0; k < 5; k++) {
		scen_start(names[k], 0);
		plat_set_immediate(false);	// the RF task runs only when stepped: its wait is where the other context acts
		plat_inject(acts[k]);
		req(RREQ_PTT, 1);
		run_hrc(600);
		SCHECK(!plat_inject_pending());	// the other context did act inside the RF task's wait
		plat_set_immediate(true);
		run_hrc(600);
		req(RREQ_PTT, 0);
		run_hrc(1500);
		plat_tap_stop();
		run_hrc(500);
		SCHECK(!plat_keyed() && !plat_b_tx() && !plat_rf_busy() && plat_reg43() == 0x3028 && plat_copy());
		scen_end();
	}
}

static void start_wait(void)
{
	req(RREQ_PTT, 1);
	run_hrc(400);
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(300);
}

extern void hrc7000_roam_probe_act(radio_sm_t *sm, roam_t *r);

static void independent_checks(void)
{
	for (unsigned delay = 499; delay <= 500; delay++) {
		scen_start(delay == 499 ? "11a ready at 499 ms" : "11b ready at 500 ms", 0);
		start_wait();
		unsigned before = entry_count;
		req(RREQ_PTT, 1);
		uint32_t began = sm.air_key_ms;
		SCHECK(began != 0 && sm.ptt && !plat_ready());
		plat_set_wedged(false);
		now = began + delay;
		radio_sm_tick(&sm, now);
		SCHECK(entry_count == before + (delay == 499));
		if (delay == 500)
			SCHECK(sm.view.tx_deny == TXDENY_REFUSED && sm.ptt);
		req(RREQ_PTT, 0);
		scen_end();
	}

	scen_start("12 permission withdrawn before readiness", 0);
	start_wait();
	unsigned before = entry_count;
	req(RREQ_PTT, 1);
	SCHECK(sm.air_key_wait);
	radio_settings_t inhibit = sm.set;
	inhibit.tx_inhibit = true;
	radio_sm_set_settings(&sm, &inhibit, now);
	plat_set_wedged(false);
	run_hrc(100);
	SCHECK(entry_count == before && sm.view.tx_deny == TXDENY_INHIBIT);
	req(RREQ_PTT, 0);
	scen_end();

	scen_start("13 TX-only VFO edit while PTT waits", 0);
	req(RREQ_VFO, 1);
	req(RREQ_VFO_SET, 446100000);
	req(RREQ_MODE, RADIO_MODE_P25);
	SCHECK(sm.view.vfo && radio_p25_running());
	start_wait();
	before = entry_count;
	req(RREQ_PTT, 1);
	uint32_t original = sm.view.ch.tx_hz;
	uint32_t changed_hz = 446200000;
	SCHECK(sm.air_key_wait && !plat_ready() && original != changed_hz);
	req(RREQ_VFO_TX, changed_hz);
	SCHECK(sm.view.ch.tx_hz == changed_hz);
	plat_set_wedged(false);
	run_hrc(100);
	printf("  original=%u changed=%u keyed_at=%u board_entries=%u\n",
	       original, changed_hz, hw.tx_hz, entry_count - before);
	SCHECK(entry_count == before);
	req(RREQ_PTT, 0);
	scen_end();

	scen_start("15 permission lost during the second talk permit", 0);
	uint32_t old_caps = board.caps;
	board.caps |= CAP_BEEP_NOT_ON_AIR;
	radio_settings_t prefs = sm.set;
	prefs.talk_permit = true;
	radio_sm_set_settings(&sm, &prefs, now);
	start_wait();
	before = entry_count;
	req(RREQ_PTT, 1);
	run_hrc(300);
	SCHECK(sm.air_key_wait && sm.air_hold_ms == 0 && !plat_ready());
	plat_set_wedged(false);
	radio_sm_tick(&sm, now);
	SCHECK(!sm.air_key_wait && sm.air_hold_ms != 0 && entry_count == before);
	prefs.tx_inhibit = true;
	radio_sm_set_settings(&sm, &prefs, now);
	run_hrc(450);
	printf("  TX inhibit=%u board_entries=%u, deny=%u\n",
	       sm.set.tx_inhibit, entry_count - before, sm.view.tx_deny);
	SCHECK(entry_count == before && sm.view.tx_deny == TXDENY_INHIBIT);
	req(RREQ_PTT, 0);
	board.caps = old_caps;
	scen_end();

	scen_start("16 request at millisecond wrap", 0);
	start_wait();
	before = entry_count;
	now = 0;
	req(RREQ_PTT, 1);
	SCHECK(sm.air_key_wait && !plat_ready());
	radio_sm_tick(&sm, now);
	printf("  time=%u wait=%u deny=%u, board_entries=%u\n",
	       now, sm.air_key_ms, sm.view.tx_deny, entry_count - before);
	SCHECK(sm.air_key_wait && sm.view.state != RS_TX_DENIED && entry_count == before);
	req(RREQ_PTT, 0);
	scen_end();

	scen_start("14 raw bench board entry before provider ready", 0);
	start_wait();
	req(RREQ_AIR_BENCH, 1);
	SCHECK(sm.air_bench);
	air_profile_t profile = { .sym_rate = 4800, .levels = 4, .shape = AIR_SHAPE_C4FM,
				  .dev_outer_hz = 1800 };
	void bench_cb(const air_event_t *e, void *ctx);
	SCHECK(board.air->open(&profile, bench_cb, NULL));
	air_tx_chunk_t c = { .nsyms = AIR_CHUNK };
	SCHECK(board.air->tx_queue(&c) && !plat_ready());
	before = entry_count;
	radio_req_t tx = { .type = RREQ_AIR_TX, .arg = 1, .arg2 = 200 };
	radio_sm_request(&sm, &tx, now);
	SCHECK(entry_count == before);
	SCHECK(!sm.bench_keyed);
	board.air->close();
	plat_set_wedged(false);
	req(RREQ_AIR_BENCH, 0);
	scen_end();

	// 17 the P25 session closed while its transmission's RF is still keyed (a mode change): the RF task owns the RF-off,
	// so no key-up in any mode, and no new P25 start, until it confirms
	scen_start("17 P25 closed while the RF is keyed", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	SCHECK(plat_keyed());
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	req(RREQ_ZONE_POS, 0);			// an FM channel: the session closes
	run_hrc(100);
	SCHECK(plat_keyed() && !plat_ready());
	unsigned e17 = entry_count;
	req(RREQ_PTT, 1);			// an FM key-up with the RF-off unconfirmed
	run_hrc(300);
	SCHECK(entry_count == e17);
	req(RREQ_PTT, 0);
	req(RREQ_ZONE_POS, 2);			// P25 again: the session reopens behind the same RF-off
	run_hrc(100);
	req(RREQ_PTT, 1);
	run_hrc(300);
	SCHECK(entry_count == e17 && !plat_ready());
	req(RREQ_PTT, 0);
	plat_set_wedged(false);
	run_hrc(300);
	SCHECK(plat_ready() && !plat_keyed());
	req(RREQ_PTT, 1);			// a fresh press, RF-off confirmed
	run_hrc(500);
	SCHECK(entry_count == e17 + 1 && plat_keyed());
	scen_end();

	// 18 an NXDN transmission aborted by a mode change: the provider never waited for its RF (no receive filter to
	// write), yet readiness and the provider's own start wait for the RF task
	scen_start("18 NXDN aborted, then a start", 0);
	add(3, "NXDN", 446100000, RADIO_MODE_NXDN, false, 2);
	air_fit2400[0] = air_fit2400[1] = AIR_FIT_RX | AIR_FIT_TX | AIR_FIT_SOFT;
	req(RREQ_RELOAD, 0);
	sm.codec = true;			// NXDN's voice is the DMR vocoder's
	run_hrc(300);
	req(RREQ_PTT, 1);
	run_hrc(400);
	SCHECK(plat_keyed());
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	req(RREQ_ZONE_POS, 0);
	run_hrc(100);
	SCHECK(plat_keyed() && !plat_ready());
	req(RREQ_ZONE_POS, 2);
	run_hrc(100);
	air_tx_chunk_t c18 = { .nsyms = AIR_CHUNK };
	(void)plat_air()->tx_queue(&c18);	// at least one chunk is queued (the engine may have queued its own)
	unsigned b18 = plat_on_calls();
	SCHECK(!plat_air()->tx_begin());
	SCHECK(plat_on_calls() == b18);
	plat_air()->tx_abort();
	plat_set_wedged(false);
	run_hrc(300);
	SCHECK(plat_ready());
	scen_end();

	// 19 a write of the transmit frequency already in force is no edit: the waiting press keeps its place
	scen_start("19 redundant TX write keeps the press", 0);
	req(RREQ_VFO, 1);
	req(RREQ_VFO_SET, 446100000);
	req(RREQ_VFO_TX, 446100000);
	req(RREQ_MODE, RADIO_MODE_P25);
	run_hrc(300);
	start_wait();
	before = entry_count;
	req(RREQ_PTT, 1);
	SCHECK(sm.air_key_wait);
	req(RREQ_VFO_TX, 446100000);
	SCHECK(sm.air_key_wait);
	plat_set_wedged(false);
	run_hrc(100);
	SCHECK(entry_count == before + 1 && plat_keyed());
	req(RREQ_PTT, 0);
	scen_end();

#if CONFIG_SATELLITE_TLE
	// 20 a satellite update that arrives while the press waits is held back by the press (no retune under it): the
	// press keys on the target it was for, and the update applies after the release
	scen_start("20 satellite update during a waiting press", 0);
	start_wait();
	before = entry_count;
	req(RREQ_PTT, 1);
	SCHECK(sm.air_key_wait && sm.air_key_hz == 446100000);
	sat_pass(2u);
	run_hrc(50);
	SCHECK(sm.view.ch.mode == RADIO_MODE_P25 && sm.view.ch.tx_hz == 446100000 && entry_count == before);
	plat_set_wedged(false);
	run_hrc(100);
	SCHECK(entry_count == before + 1 && plat_keyed() && hw.tx_hz == 446100000);
	req(RREQ_PTT, 0);
	run_hrc(1500);
	SCHECK(sm.view.ch.mode == RADIO_MODE_FM && !plat_keyed());
	scen_end();
#endif

	// 21 the raw bench entered from a selected DMR channel, with the RF-off of a P25 transmission pending: the channel's
	// mode owns nothing, the bench does, so the board's entry waits (round 20)
	scen_start("21 raw bench from DMR, RF-off pending", 0);
	req(RREQ_PTT, 1);
	run_hrc(400);
	SCHECK(plat_keyed());
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(300);				// the transmission is over, the RF task still wedged
	req(RREQ_ZONE_POS, 3);			// a DMR channel
	run_hrc(100);
	SCHECK(sm.view.ch.mode == RADIO_MODE_DMR && !plat_ready());
	radio_req_t b21 = { .type = RREQ_AIR_BENCH, .arg = 1 | (7 << 8), .arg2 = 0 };
	radio_sm_request(&sm, &b21, now);
	SCHECK(sm.air_bench);
	air_profile_t pr21 = { .sym_rate = 4800, .levels = 4, .shape = AIR_SHAPE_C4FM, .dev_outer_hz = 1800 };
	void bench_cb(const air_event_t *e, void *ctx);
	(void)board.air->open(&pr21, bench_cb, NULL);
	air_tx_chunk_t c21 = { .nsyms = AIR_CHUNK };
	(void)board.air->tx_queue(&c21);
	unsigned e21 = entry_count;
	radio_req_t t21 = { .type = RREQ_AIR_TX, .arg = 1 | (8 << 8), .arg2 = 200 };
	radio_sm_request(&sm, &t21, now);
	SCHECK(entry_count == e21 && !sm.bench_keyed && !plat_b_tx());
	board.air->close();
	plat_set_wedged(false);
	req(RREQ_AIR_BENCH, 0);
	scen_end();

	// 22 DMR key-ups, by who owns the operation: one with no air transmission before it is not held (positive control);
	// one right after an air transmission whose RF-off is pending waits for it (negative control)
	scen_start("22 DMR key-up, positive and negative control", 0);
	sm.codec = true;
	req(RREQ_ZONE_POS, 3);
	run_hrc(200);
	unsigned e22 = entry_count;
	req(RREQ_PTT, 1);
	run_hrc(300);
	SCHECK(entry_count == e22 + 1 && sm.view.state == RS_TX);
	req(RREQ_PTT, 0);
	run_hrc(600);
	req(RREQ_ZONE_POS, 2);
	run_hrc(300);
	req(RREQ_PTT, 1);
	run_hrc(400);
	SCHECK(plat_keyed());
	plat_set_wedged(true);
	req(RREQ_PTT, 0);
	run_hrc(300);
	req(RREQ_ZONE_POS, 3);
	run_hrc(100);
	e22 = entry_count;
	req(RREQ_PTT, 1);
	run_hrc(200);
	SCHECK(entry_count == e22 && sm.view.state != RS_TX);
	req(RREQ_PTT, 0);
	plat_set_wedged(false);
	run_hrc(300);
	req(RREQ_PTT, 1);
	run_hrc(300);
	SCHECK(entry_count == e22 + 1 && sm.view.state == RS_TX);
	req(RREQ_PTT, 0);
	scen_end();

	// 23 a hotspot configured while an air transmission's RF-off is pending: the board entry waits, the configuration
	// stays, and the arm follows when the RF task confirms (round 21)
	for (int order = 0; order < 2; order++) {
		scen_start(order ? "23b hotspot power, then frequency, RF-off pending" : "23a hotspot frequency, then power, RF-off pending", 0);
		start_wait();
		SCHECK(!plat_ready() && sm.air_rf_owed);
		unsigned e23 = entry_count;
		req(RREQ_HS_ENTER, 446100000);
		radio_req_t f23 = { .type = RREQ_HS_FREQ, .arg = 446100000, .arg2 = 446100000 };
		if (order) {
			req(RREQ_HS_POWER, 128);
		}
		radio_sm_request(&sm, &f23, now);
		if (!order) {
			req(RREQ_HS_POWER, 128);
		}
		SCHECK(sm.hotspot && !sm.dmr_keyed && entry_count == e23 && sm.hs_power_due);
		run_hrc(300);				// repeated polls while pending: still no entry, still wanted
		SCHECK(!sm.dmr_keyed && entry_count == e23 && sm.hs_power_due);
		plat_set_wedged(false);
		run_hrc(500);
		SCHECK(sm.dmr_keyed && entry_count == e23 + 1 && !sm.hs_power_due && hw.tx_hz == 446100000);
		run_hrc(500);				// armed once, not again
		SCHECK(entry_count == e23 + 1);
		req(RREQ_HS_LEAVE, 0);
		scen_end();
	}

	// 24 settings changed while the arm waits: what is armed is the current frequency and power, never the first ones
	scen_start("24 hotspot settings change while the arm waits", 0);
	start_wait();
	unsigned e24 = entry_count;
	req(RREQ_HS_ENTER, 446100000);
	radio_req_t f24 = { .type = RREQ_HS_FREQ, .arg = 446100000, .arg2 = 446100000 };
	radio_sm_request(&sm, &f24, now);
	req(RREQ_HS_POWER, 128);
	run_hrc(100);
	f24.arg = 446200000;
	f24.arg2 = 446200000;
	radio_sm_request(&sm, &f24, now);
	req(RREQ_HS_POWER, 0);
	uint8_t p24 = sm.hs_power;
	SCHECK(entry_count == e24 && !sm.dmr_keyed);
	plat_set_wedged(false);
	run_hrc(500);
	SCHECK(sm.dmr_keyed && entry_count == e24 + 1 && hw.tx_hz == 446200000 && hw.tx_power == p24);
	req(RREQ_HS_LEAVE, 0);
	scen_end();

	// 25 teardown, and a permission lost, while the arm waits: nothing arms afterwards
	for (int how = 0; how < 3; how++) {
		static const char *const n25[] = { "25a leave while the arm waits", "25b leave and enter again while the arm waits",
						   "25c TX inhibit while the arm waits" };
		scen_start(n25[how], 0);
		start_wait();
		unsigned e25 = entry_count;
		req(RREQ_HS_ENTER, 446100000);
		radio_req_t f25 = { .type = RREQ_HS_FREQ, .arg = 446100000, .arg2 = 446100000 };
		radio_sm_request(&sm, &f25, now);
		req(RREQ_HS_POWER, 128);
		SCHECK(sm.hs_power_due && entry_count == e25);
		if (how == 0) {
			req(RREQ_HS_LEAVE, 0);
		} else if (how == 1) {
			req(RREQ_HS_LEAVE, 0);
			req(RREQ_HS_ENTER, 446100000);	// a new session that has no frequency yet
		} else {
			sm.set.tx_inhibit = true;
		}
		SCHECK(how == 2 || !sm.hs_power_due);
		plat_set_wedged(false);
		run_hrc(800);
		SCHECK(!sm.dmr_keyed && entry_count == e25 && !plat_keyed());
		sm.set.tx_inhibit = false;
		if (how != 0) {
			req(RREQ_HS_LEAVE, 0);
		}
		scen_end();
	}

	// 26 negative control: nothing pending, the hotspot arms at once and is not marked as waiting
	scen_start("26 hotspot arm with the RF quiet", 0);
	unsigned e26 = entry_count;
	req(RREQ_HS_ENTER, 446100000);
	radio_req_t f26 = { .type = RREQ_HS_FREQ, .arg = 446100000, .arg2 = 446100000 };
	radio_sm_request(&sm, &f26, now);
	req(RREQ_HS_POWER, 128);
	SCHECK(sm.dmr_keyed && entry_count >= e26 + 1 && !sm.hs_power_due);	// the frequency arms, a changed level arms again
	req(RREQ_HS_LEAVE, 0);
	scen_end();

	// 27 to 29: the other DMR key-up clients at a pending RF-off (KEYUP_BUSY): the SFR role, the roaming probe and a
	// queued packet. Each is asked again from the state of the moment it may go, never from the one it was asked in
	static const uint8_t ip27[12] = { 0x13, 0x88, 0x13, 0x88, 0, 12, 0, 0, 'p', 'i', 'n', 'g' };

	// 27 the SFR repeater role, selected while the RF-off is pending, starts once, on recovery
	for (int how = 0; how < 4; how++) {
		static const char *const n27[] = { "27a SFR role selected at a pending RF-off starts on recovery",
						   "27b SFR role deselected while it waits stays off",
						   "27c SFR role with TX inhibit set while it waits stays off",
						   "27d SFR role left and selected again while it waits starts once" };
		scen_start(n27[how], 0);
		sm.codec = true;
		chans[4].sfr_flag1 = SFR_CHANNEL_FLAG1_ENABLED;
		chans[4].sfr_a = SFR_ROLE_RPT_STANDARD;
		req(RREQ_ZONE_POS, 2);
		run_hrc(100);
		start_wait();
		run_hrc(900);
		SCHECK(sm.air_rf_owed && !plat_ready());
		unsigned e27 = entry_count;
		req(RREQ_ZONE_POS, 3);
		run_hrc(100);
		SCHECK(sm.view.ch.mode == RADIO_MODE_DMR && sm.dmr_running && !sm.dmr_keyed && !sm.sfr_rpt);
		SCHECK(sm.view.dmr.sfr_role == SFR_ROLE_RPT_STANDARD);
		run_hrc(300);				// repeated polls while pending: no entry, the call stack is left alone
		SCHECK(entry_count == e27 && !sm.sfr_rpt && sm.sfr_denied);
		if (how == 1) {
			req(RREQ_ZONE_POS, 0);
		} else if (how == 2) {
			sm.set.tx_inhibit = true;
		} else if (how == 3) {
			req(RREQ_ZONE_POS, 0);
			req(RREQ_ZONE_POS, 3);
		}
		plat_set_wedged(false);
		run_hrc(1500);
		if (how == 0 || how == 3) {
			SCHECK(sm.sfr_rpt && sm.dmr_keyed && !sm.sfr_denied && entry_count == e27 + 1);
			run_hrc(500);
			SCHECK(entry_count == e27 + 1);	// once, not again
		} else {
			SCHECK(!sm.sfr_rpt && entry_count == e27);
		}
		sm.set.tx_inhibit = false;
		req(RREQ_ZONE_POS, 0);
		chans[4].sfr_flag1 = 0;
		scen_end();
	}

	// 28 the roaming probe is the visit's own: kept while it waits, sent once, dropped when the visit ends
	for (int how = 0; how < 4; how++) {
		static const char *const n28[] = { "28a roaming probe held for the RF-off goes in the same visit",
						   "28b roaming probe dropped when the visit ends first",
						   "28c roaming probe refused by TX inhibit is not asked again",
						   "28d roaming probe never goes twice" };
		scen_start(n28[how], 0);
		sm.codec = true;
		req(RREQ_ZONE_POS, 2);
		run_hrc(100);
		start_wait();
		run_hrc(900);
		req(RREQ_ZONE_POS, 3);
		run_hrc(100);
		SCHECK(sm.view.ch.mode == RADIO_MODE_DMR && sm.dmr_running && sm.air_rf_owed && !plat_ready());
		unsigned e28 = entry_count;
		roam_t r28 = { .state = ROAM_SEARCH, .cfg.probe = ROAM_PROBE_WAKE, .tuned_ms = now - ROAM_SETTLE_MS };
		SCHECK(roam_poll(&r28, now, 0, false) == ROAM_ACT_PROBE);
		hrc7000_roam_probe_act(&sm, &r28);
		SCHECK(!sm.roam_probing && entry_count == e28 && !r28.probed);
		run_hrc(300);				// repeated polls: offered again, still nothing keyed
		SCHECK(roam_poll(&r28, now, 0, false) == ROAM_ACT_PROBE);
		hrc7000_roam_probe_act(&sm, &r28);
		SCHECK(entry_count == e28 && !r28.probed && !r28.probe_sent);
		if (how == 1) {
			run_hrc(1500);			// the dwell ends with the RF-off still pending
			SCHECK(roam_poll(&r28, now, 0, false) != ROAM_ACT_PROBE);
		}
		if (how == 2) {
			sm.set.tx_inhibit = true;
		}
		plat_set_wedged(false);
		run_hrc(600);
		SCHECK(plat_ready() && entry_count == e28);
		roam_act_t a28 = roam_poll(&r28, now, 0, false);
		if (how == 1) {
			SCHECK(a28 != ROAM_ACT_PROBE && entry_count == e28);
		} else if (how == 2) {
			SCHECK(a28 == ROAM_ACT_PROBE);
			hrc7000_roam_probe_act(&sm, &r28);
			SCHECK(r28.probed && !r28.probe_sent && entry_count == e28 && roam_poll(&r28, now, 0, false) != ROAM_ACT_PROBE);
		} else {
			SCHECK(a28 == ROAM_ACT_PROBE);
			hrc7000_roam_probe_act(&sm, &r28);
			SCHECK(sm.roam_probing && r28.probe_sent && entry_count == e28 + 1 && r28.probes == 1);
			SCHECK(roam_poll(&r28, now, 0, false) != ROAM_ACT_PROBE);	// no second one, even after the first ends
			run_hrc(600);
			SCHECK(roam_poll(&r28, now, 0, false) != ROAM_ACT_PROBE && entry_count == e28 + 1);
		}
		sm.set.tx_inhibit = false;
		run_hrc(600);
		scen_end();
	}

	// 29 a packet queued at a pending RF-off is for the target it was queued at
	for (int how = 0; how < 12; how++) {
		static const char *const n29[] = { "29a queued packet goes out once the RF-off confirms",
						   "29b queued packet is cancelled by a TX-only edit",
						   "29c queued packet is cancelled by an edit away and back",
						   "29d queued packet ignores a redundant write",
						   "29e queued packet is not started with TX inhibit set",
						   "29f the next packet after a cancelled one goes out normally",
						   "29g an unrelated press and release keeps the same-target packet",
						   "29h repeated releases keep the same-target packet",
						   "29i a press and release, then a genuine edit, cancels the packet",
						   "29j an edit before the packet was queued does not cancel it",
						   "29k a DMR restart (air stop) keeps the same-target packet",
						   "29l the edit still cancels a packet queued after 70000 earlier requests" };
		scen_start(n29[how], 0);
		sm.codec = true;
		req(RREQ_ZONE_POS, 2);
		run_hrc(100);
		start_wait();
		run_hrc(900);
		req(RREQ_VFO, 1);
		req(RREQ_MODE, RADIO_MODE_DMR);
		req(RREQ_VFO_SET, 438500000);
		req(RREQ_VFO_TX, 438500000);
		run_hrc(200);
		SCHECK(!plat_ready() && sm.view.vfo && sm.view.ch.mode == RADIO_MODE_DMR && sm.view.ch.tx_hz == 438500000);
		unsigned e29 = entry_count;
		if (how == 11) {
			for (unsigned n = 0; n < 70000u; n++) {	// more requests than any 16-bit identity holds, each ended by an edit
				bool queued = dmrDataServiceSendIP(false, 9991234, DMR_DATA_IP_OURS, DMR_DATA_IP_OURS, DMR_IP_TTL_DEFAULT,
								   DMR_IP_PROTO_UDP, ip27, sizeof(ip27));
				run_hrc(15);
				req(RREQ_VFO_TX, n & 1u ? 438500000 : 438600000);
				run_hrc(15);
				if (!queued || dmrDataServiceIpBusy() || entry_count != e29) {
					SCHECK(0);
					break;
				}
			}
			req(RREQ_VFO_TX, 438500000);
			run_hrc(30);
		}
		if (how == 9) {
			req(RREQ_VFO_TX, 438600000);	// edited away and back before the packet exists: no request to cancel
			req(RREQ_VFO_TX, 438500000);
		}
		SCHECK(dmrDataServiceSendIP(false, 9991234, DMR_DATA_IP_OURS, DMR_DATA_IP_OURS, DMR_IP_TTL_DEFAULT,
					    DMR_IP_PROTO_UDP, ip27, sizeof(ip27)));
		run_hrc(250);
		SCHECK(dmrDataServiceIpBusy() && entry_count == e29);
		if (how == 1 || how == 5 || how == 11) {
			req(RREQ_VFO_TX, 438600000);
		} else if (how == 2) {
			req(RREQ_VFO_TX, 438600000);
			req(RREQ_VFO_TX, 438500000);
		} else if (how == 3) {
			req(RREQ_VFO_TX, 438500000);
		} else if (how == 6 || how == 7 || how == 8) {
			req(RREQ_PTT, 1);			// a press of its own, released: no new target
			run_hrc(60);
			req(RREQ_PTT, 0);
			if (how == 7) {
				req(RREQ_PTT, 0);
				req(RREQ_PTT, 0);
			}
			if (how == 8) {
				req(RREQ_VFO_TX, 438600000);
			}
		} else if (how == 10) {
			radio_req_t again = { .type = RREQ_MODE, .arg = RADIO_MODE_DMR };	// the same mode: the DMR stack restarts
			radio_sm_request(&sm, &again, now);
		} else if (how == 4) {
			radio_settings_t inhibit = sm.set;
			inhibit.tx_inhibit = true;
			radio_sm_set_settings(&sm, &inhibit, now);
		}
		run_hrc(200);				// repeated polls while pending
		SCHECK(entry_count == e29);
		plat_set_wedged(false);
		run_hrc(2500);
		if (how == 0 || how == 3 || how == 6 || how == 7 || how == 9 || how == 10) {
			SCHECK(!dmrDataServiceIpBusy() && dmrDataServiceIpResult() == DMR_REQ_OK && entry_count == e29 + 1);
		} else if (how == 4) {
			SCHECK(entry_count == e29);	// denied at every start: the request waits, then times out, never keyed
			run_hrc(10000);
			SCHECK(!dmrDataServiceIpBusy() && dmrDataServiceIpResult() != DMR_REQ_OK && entry_count == e29);
		} else {
			SCHECK(!dmrDataServiceIpBusy() && dmrDataServiceIpResult() != DMR_REQ_OK && entry_count == e29);
		}
		if (how == 5) {
			req(RREQ_VFO_TX, 438500000);	// back on the target the radio started with: a new request, bound afresh
			run_hrc(200);
			SCHECK(dmrDataServiceSendIP(false, 9991234, DMR_DATA_IP_OURS, DMR_DATA_IP_OURS, DMR_IP_TTL_DEFAULT,
						    DMR_IP_PROTO_UDP, ip27, sizeof(ip27)));
			run_hrc(2500);
			SCHECK(!dmrDataServiceIpBusy() && dmrDataServiceIpResult() == DMR_REQ_OK && entry_count == e29 + 1 &&
			       hw.tx_hz == 438500000);
		}
		if (how == 4) {
			radio_settings_t on = sm.set;
			on.tx_inhibit = false;
			radio_sm_set_settings(&sm, &on, now);
		}
		scen_end();
	}

	// 30 a request's tries are for the target it was made for: cancelling it ends the request, not only its list, so no
	// retry producer (confirmed IP, the acknowledged text, the signaling) sends it on the new target. Each kind in each
	// state; the controls show a valid retry and a fresh request at the new target
	{
		static const char *const kn[] = { "confirmed IP", "acknowledged text over IP", "acknowledged ETSI text", "call alert" };
		static const char *const mn[] = { "list waiting for the RF-off", "waiting for the response", "waiting, edited away and back",
						  "edit after the list is over", "no edit (valid retry)", "fresh request at the new target" };
		dmrDataSettings_t saved30, conf30;
		dmrDataServiceGetSettings(&saved30);
		conf30 = saved30;
		conf30.ipConfirmed = DMR_IPC_ALL;
		conf30.ipConfirmedTries = 3;
		for (int kind = 0; kind < 4; kind++) {
			for (int mode = 0; mode < 6; mode++) {
				char name[128];
				snprintf(name, sizeof(name), "30 %s, %s", kn[kind], mn[mode]);
				scen_start(name, 0);
				sm.codec = true;
				dmrDataServiceSetSettings(&conf30);
				if (mode == 0) {
					req(RREQ_ZONE_POS, 2);
					run_hrc(100);
					start_wait();
					run_hrc(900);
				}
				req(RREQ_VFO, 1);
				req(RREQ_MODE, RADIO_MODE_DMR);
				req(RREQ_VFO_SET, 438500000);
				req(RREQ_VFO_TX, 438500000);
				run_hrc(300);
				SCHECK(sm.view.vfo && sm.view.ch.mode == RADIO_MODE_DMR && sm.view.ch.tx_hz == 438500000);
				dmrDataStats_t s0, s1;
				dmrDataServiceGetStats(&s0);
				unsigned e30 = entry_count;
				bool queued = kind == 0 ? dmrDataServiceSendIP(false, 9991234, DMR_DATA_IP_OURS, DMR_DATA_IP_OURS,
							DMR_IP_TTL_DEFAULT, DMR_IP_PROTO_UDP, ip27, sizeof(ip27)) :
					      kind == 1 ? dmrDataServiceSendSMSFormat(false, 9991234, "hi", true, DMR_SMS_FORMAT_ETSI_IP) :
					      kind == 2 ? dmrDataServiceSendSMSFormat(false, 9991234, "hi", true, DMR_SMS_FORMAT_ETSI) :
							  dmrDataServiceCallAlert(9991234);
				SCHECK(queued);
				if (mode != 0) {
					for (int i = 0; i < 200 && entry_count == e30; i++) {
						run_hrc(5);
					}
					SCHECK(entry_count == e30 + 1);
					run_hrc(100);
					for (int i = 0; i < 600 && sm.view.state != RS_IDLE; i++) {	// edits wait for the end of the list
						run_hrc(10);
					}
					run_hrc(200);			// the request waits for its answer
					SCHECK(sm.view.state == RS_IDLE);
				} else {
					run_hrc(250);
					SCHECK(entry_count == e30);
				}
				unsigned first = entry_count;
				if (mode == 0 || mode == 1 || mode == 3 || mode == 5) {
					req(RREQ_VFO_TX, 438600000);
				} else if (mode == 2) {
					req(RREQ_VFO_TX, 438600000);
					req(RREQ_VFO_TX, 438500000);
				}
				SCHECK(mode == 4 || mode == 0 || sm.view.ch.tx_hz != 438500000 || mode == 2);
				if (mode == 0) {
					plat_set_wedged(false);
				}
				run_hrc(9500);			// longer than every answer wait: a retry would have gone by now
				dmrDataServiceGetStats(&s1);
				if (mode == 4) {
					SCHECK(entry_count > first);	// valid retry: the request goes again on its own target
					SCHECK(hw.tx_hz == 438500000);
				} else {
					SCHECK(entry_count == first);	// no retry, no first start, on any target
					SCHECK(s1.smsFailed >= s0.smsFailed);
					SCHECK(!dmrDataServiceIpBusy());
					if (kind == 0) {
						SCHECK(dmrDataServiceIpResult() != DMR_REQ_OK);
					}
				}
				if (mode == 5) {
					bool again = kind == 0 ? dmrDataServiceSendIP(false, 9991234, DMR_DATA_IP_OURS, DMR_DATA_IP_OURS,
							DMR_IP_TTL_DEFAULT, DMR_IP_PROTO_UDP, ip27, sizeof(ip27)) :
						     kind == 1 ? dmrDataServiceSendSMSFormat(false, 9991234, "hi", true, DMR_SMS_FORMAT_ETSI_IP) :
						     kind == 2 ? dmrDataServiceSendSMSFormat(false, 9991234, "hi", true, DMR_SMS_FORMAT_ETSI) :
								 dmrDataServiceCallAlert(9991234);
					SCHECK(again);
					run_hrc(600);
					SCHECK(entry_count == first + 1 && hw.tx_hz == 438600000);	// fresh: at the target of its own time
				}
				run_hrc(9500);			// whatever is left ends: no list is left behind
				dmrDataServiceSetSettings(&saved30);
				scen_end();
			}
		}
	}

	// 31 one target identity from acceptance (the service's mailbox, filled before the radio task's next tick) through the
	// last retry: a change of frequency, slot or color code, away and back included, ends every request made before it;
	// the same value written again, a redundant retune and any request made after the change keep going
	{
		static const char *const n31[] = {
			"31a text in the mailbox, TX edited before the tick", "31b alert in the mailbox, TX edited before the tick",
			"31c text retry after a slot change", "31d text retry after a color code change",
			"31e text retry after the slot away and back", "31f text retry after the color code away and back",
			"31g text retry after a redundant RX write (control)", "31h text retry after the same slot written again (control)",
			"31i text retry after the same color code written again (control)",
			"31j text in the mailbox, TX edited before the tick, then a newer one",
			"31k text accepted after the TX edit goes at the new target (control)",
			"31l alert accepted after the TX edit goes at the new target (control)" };
		for (int kind = 0; kind < 12; kind++) {
			scen_start(n31[kind], 0);
			sm.codec = true;
			req(RREQ_VFO, 1);
			req(RREQ_MODE, RADIO_MODE_DMR);
			req(RREQ_VFO_SET, 438500000);
			req(RREQ_VFO_TX, 438500000);
			run_hrc(300);
			unsigned before = entry_count;
			dmrDataStats_t s0;
			dmrDataServiceGetStats(&s0);
			if (kind < 2 || kind == 9) {
				SCHECK(kind == 1 ? dmr_signal_call_alert(9991234) : sms_send(9991234, false, "hi", true, DMR_SMS_FORMAT_ETSI));
				req(RREQ_VFO_TX, 438600000);		// the edit comes before the service's tick takes the request
				if (kind == 9) {
					SCHECK(sms_send(9991234, false, "ho", true, DMR_SMS_FORMAT_ETSI));	// newer: for the new target
				}
				run_hrc(2500);
				if (kind == 9) {
					SCHECK(entry_count > before && hw.tx_hz == 438600000);
				} else {
					SCHECK(entry_count == before);
					dmrDataStats_t s1;
					dmrDataServiceGetStats(&s1);
					SCHECK(kind == 1 || s1.smsFailed == s0.smsFailed + 1);
				}
			} else if (kind == 10 || kind == 11) {
				req(RREQ_VFO_TX, 438600000);
				run_hrc(100);
				SCHECK(kind == 11 ? dmr_signal_call_alert(9991234) : sms_send(9991234, false, "hi", true, DMR_SMS_FORMAT_ETSI));
				run_hrc(2500);
				SCHECK(entry_count > before && hw.tx_hz == 438600000);
			} else {
				SCHECK(dmrDataServiceSendSMSFormat(false, 9991234, "hi", true, DMR_SMS_FORMAT_ETSI));
				run_hrc(2000);
				SCHECK(entry_count > before && sm.view.state == RS_IDLE);
				before = entry_count;
				uint8_t ts = sm.view.dmr.ts, cc = sm.view.dmr.cc;
				if (kind == 2 || kind == 4) {
					req(RREQ_DMR_TS, ts == 1 ? 2 : 1);
					SCHECK(sm.view.dmr.ts != ts);
					if (kind == 4) {
						req(RREQ_DMR_TS, ts);
					}
				} else if (kind == 3 || kind == 5) {
					req(RREQ_DMR_CC, (cc + 1) % 16);
					SCHECK(sm.view.dmr.cc != cc);
					if (kind == 5) {
						req(RREQ_DMR_CC, cc);
					}
				} else if (kind == 6) {
					req(RREQ_VFO_SET, sm.view.ch.rx_hz);
				} else if (kind == 7) {
					req(RREQ_DMR_TS, ts);
				} else {
					req(RREQ_DMR_CC, cc);
				}
				run_hrc(9500);
				if (kind >= 6) {
					SCHECK(entry_count > before);	// the request's own retry, on its own target
				} else {
					SCHECK(entry_count == before);
				}
			}
			run_hrc(12000);		// every retry of the scenario's requests runs out before the next one starts
			scen_end();
		}
	}
}

void bench_cb(const air_event_t *e, void *ctx) { (void)e; (void)ctx; }

int main(void)
{
	scen_all();
	independent_checks();
	unsigned total = 0;
	for (int i = 0; i < 6; i++) {
		total += violations[i];
		printf("%-60s %u\n", plat_vname[i], violations[i]);
	}
	printf("# coreHarness: %d checks, %d failures, %u invariant violations\n", checks, failures, total);
	return failures != 0 || total != 0;
}
