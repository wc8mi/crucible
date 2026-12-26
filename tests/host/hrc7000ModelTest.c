// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The transition sweep of the HR_C7000 RF-off handoff: every sequence of up to DEPTH operations (hrc7000PlatModel.h: the
// production RF task, glue and provider over fakes, and the board model) is replayed from a clean state and judged. Usage:
// hrc7000ModelTest [depth] (default 3; 4 takes minutes). docs/spec/modem-hrc7000.md 10.5
#include "hrc7000PlatModel.h"

// ---------------------------------------------------------------- the invariants
static const char *vname[NV] = {
	"V1 copy runs while the RF chip is keyed", "V2 copy starts before the session's filter is written",
	"V3 filter written while the RF is keyed", "V4 pending() false with the RF keyed or a sequence in flight",
	"Q1 RF not quiet after drain", "Q2 copy state wrong after drain", "Q3 filter wrong after drain and retune",
	"Q4 a wait is still open after drain", "Q5 key-up refused after drain", "Q6 board profile out of step with session",
	"V5 an accepted key-up never keyed the chip",
	"R1 tx_ready true while the RF-off is unconfirmed", "R2 the provider starts a TX while the RF-off is unconfirmed",
};
static const bool required[NV] = { 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 1, 1 };
static unsigned long count[NV];
static int first_len[NV];
static char first_seq[NV][256];
static int seq_k[16], seq_n;
static int cur_imm, cur_wedge;
static void note(int v);
static void note(int v)
{
	count[v]++;
	if (getenv("MODEL_TRACE") && seq_n == 0) {
		printf("trace: %s at clock %u reg43 %04x copy %d tx_pin %d b_tx %d\n", vname[v], clock_us, reg43, AIR->copy, tx_pin, b_tx);
	}
	if (first_len[v] == 0 || seq_n < first_len[v]) {
		first_len[v] = seq_n;
		char *p = first_seq[v];
		p += sprintf(p, "[imm=%d wedge=%d]", cur_imm, cur_wedge);
		for (int i = 0; i < seq_n; i++) {
			p += sprintf(p, " %s", optab[seq_k[i]].name);
		}
	}
}

static bool copy_prev;
static bool copy_now(void) { return AIR->copy; }
static void instant_checks(void)
{
	bool c = copy_now();
	// P25 Phase 1 sessions and the raw tap are the scope the handoff claims; NXDN, Phase 2, DMR and FM start the copy at
	// once as the release always did
	bool scope = sess_p25 || TAP;
	if (c && !copy_prev && scope) {			// the copy started during this operation
		if (tx_pin) {
			note(V_COPY_ON_KEYED);
		}
#ifdef RESUME_ANY
		if (reg43 != want_d()) {
#else
		if (b_have_rx && reg43 != want_d()) {
#endif
			note(V_COPY_BEFORE_FILTER);
			v2_t0 = clock_us;
			v2_open = true;
		}
	}
	if (c && tx_pin && copy_prev && scope) {
		note(V_COPY_ON_KEYED);
	}
	copy_prev = c;
	if (bad_write_keyed) {
		note(V_WRITE_KEYED);
		bad_write_keyed = 0;
	}
}

static void drain(void)
{
	wedged = false;
	immediate = false;
	wait_hook = NULL;
	for (int round = 0; round < 3; round++) {
		step();
		clock_us += 150000;
		if (air_on || tap_on) {
			hrc7000_air_poll(AIR);
		}
		step();
		if (b_tx || tx_pin) {
			core_tx_off();		// the core's TX off follows TX_DONE (or its time-out)
		}
		step();
	}
	if (mode_away) {
		op_resume();
	}
	step();
	if (air_on || tap_on) {
		hrc7000_air_poll(AIR);
	}
	board_retune();
	step();
	instant_checks();
}

static void quiescence_checks(void)
{
	if (tx_pin || rf_tx || rf_busy
#ifdef VARIANT_HANDOFF
	    || hrc_rfburst_pending()
#endif
	    ) {
		note(Q_RF_QUIET);
	}
	bool want_copy = (air_on) && !mode_away;
	if (SESS && !(AIR->fit & AIR_FIT_RX)) {
		want_copy = false;
	}
	if (AIR->copy != want_copy) {
		note(Q_COPY);
	}
	if (want_copy && b_have_rx && !b_tx && reg43 != want_d()) {
		note(Q_FILTER);
	}
#ifdef VARIANT_HANDOFF
	if (AIR->copy_wait || AIR->handoff != 0 || AIR->restoring != 0) {
		note(Q_NO_STUCK_WAIT);
	}
#endif
	if (c4fm != (SESS && sess_p25)) {
		note(Q_SESSION_STATE);
	}
	if (SESS && !(AIR->tx != HRC7000_AIR_RX)) {
		air_tx_chunk_t c = chunk(5);
		bool ok = hrc_air.tx_queue(&c) && hrc_air.tx_queue(&c) && hrc_air.tx_begin();
		if (!ok) {
			note(Q_LIVE_KEYUP);
		}
	}
}


// The copy-before-filter window of a candidate that does not wait: a P25 transmission ends with its last chunk, the RF
// task running at once (the ordinary case) or wedged until the core's TX off cuts in 20 ms later (TX_DONE, the radio
// task's tick, hw_tx_off). Measured on the model's clock from the copy's start to the P25 word's write
static void window_test(void)
{
	for (int wedge = 0; wedge < 2; wedge++) {
		fresh();
		op_open_p25();
		immediate = !wedge;
		wedged = wedge;
		cur_wedge_flag = wedge;
		v2_open = false;
		v2_max_us = v2_max_wedged_us = 0;
		copy_prev = AIR->copy;
		op_key();
		instant_checks();
		op_end_last();
		instant_checks();
		if (wedge) {
			clock_us += 20000;
			core_tx_off();
			instant_checks();
		}
		step();
		printf("  window, RF task %-8s: %6u us from the copy's start to the P25 word%s\n", wedge ? "wedged" : "running",
		       wedge ? v2_max_wedged_us : v2_max_us, v2_open ? " (never)" : "");
	}
}

static unsigned long nseq;
static void run_seq(void)
{
	fresh();
	immediate = cur_imm;
	wedged = cur_wedge;
	cur_wedge_flag = cur_wedge;
	v2_open = false;
	copy_prev = false;
	for (int i = 0; i < seq_n; i++) {
		run_op(seq_k[i]);
		instant_checks();
	}
	drain();
	quiescence_checks();
	nseq++;
}
static void enumerate(int depth)
{
	if (seq_n == depth) {
		run_seq();
		return;
	}
	for (int k = 0; k < nops; k++) {
		seq_k[seq_n++] = k;
		enumerate(depth);
		seq_n--;
	}
}

static void trace_state(const char *after)
{
	printf("  after %-32s copy=%d pin=%d rf_tx=%d busy=%d b_tx=%d reg43=%04x c4fm=%d air_on=%d open=%d tap=%d wait=%d\n", after,
	       AIR->copy, tx_pin, rf_tx, rf_busy, b_tx, reg43, c4fm, air_on, air_on && AIR->open, air_on && AIR->tap,
#ifdef VARIANT_HANDOFF
	       AIR->copy_wait
#else
	       0
#endif
	       );
}
// replay: hrc7000ModelTest 0 replay <imm> <wedge> op op ...   prints the state after each operation
static int replay(int argc, char **argv)
{
	cur_imm = atoi(argv[3]);
	cur_wedge = atoi(argv[4]);
	fresh();
	immediate = cur_imm;
	wedged = cur_wedge;
	cur_wedge_flag = cur_wedge;
	copy_prev = false;
	for (int i = 5; i < argc; i++) {
		int k = -1;
		for (int j = 0; j < nops; j++) {
			if (strcmp(optab[j].name, argv[i]) == 0) {
				k = j;
			}
		}
		if (k < 0) {
			printf("unknown op %s\n", argv[i]);
			return 2;
		}
		seq_k[seq_n = i - 5 + 1 - 1] = k;
		seq_n = i - 5 + 1;
		run_op(k);
		instant_checks();
		trace_state(argv[i]);
	}
	drain();
	trace_state("drain");
	quiescence_checks();
	for (int v = 0; v < NV; v++) {
		if (count[v]) {
			printf("  violated: %s (%lu)\n", vname[v], count[v]);
		}
	}
	return 0;
}

int main(int argc, char **argv)
{
	int depth = argc > 1 ? atoi(argv[1]) : 3;
	profiles();
	build_ops();
	if (argc > 5 && strcmp(argv[2], "replay") == 0) {
		return replay(argc, argv);
	}
	for (cur_wedge = 0; cur_wedge < 2; cur_wedge++) {
		for (cur_imm = 0; cur_imm < 2; cur_imm++) {
			if (cur_wedge && cur_imm) {
				continue;
			}
			seq_n = 0;
			enumerate(depth);
		}
	}
	window_test();
	int bad = 0;
	printf("tree %s: %lu sequences of %d operations from %d (%d scheduler modes)\n", "hrc7000", nseq, depth, nops, 3);
	for (int v = 0; v < NV; v++) {
		printf("  %-4s %-70s %9lu %s\n", required[v] ? "REQ" : "info", vname[v], count[v], count[v] ? "" : "");
		if (count[v]) {
			printf("       shortest (%d ops): %s\n", first_len[v], first_seq[v]);
			if (required[v]) {
				bad++;
			}
		}
	}
	printf("%s\n", bad ? "RESULT: required invariants violated" : "RESULT: all required invariants hold");
	return bad != 0;
}
