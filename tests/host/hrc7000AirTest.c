// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// HR_C7000 air interface provider and receive tap (drivers/modem/hrc7000/hrc7000_air.c; docs/spec/modem-hrc7000.md 10)
// on plain arrays standing in for the modem registers and buffers, with a stub soft modem that records what it is fed:
// the copy set-up and its undoing, every sample once and in order from the interrupt to the tap and the soft modem,
// time stamps, overrun and the receiver's restart at the gap, the copy set up again after a lost request, transmit
// halves per slot boundary with no stale half, idle on underrun, last-chunk padding, the modulation bytes set and put
// back, abort, the watchdog, suspend / resume, open / close / open, the DMR engine on the same memory after close, and
// a seeded fuzz of interrupt and task order.
#include <stdio.h>
#include <string.h>
#include "modem/hrc7000/hrc7000_air.h"
#include "fuzz.h"

static int failures, checks;

#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	failures++; } } while (0)

#define REG(off)	regs[(off) / 4]
#define PHY_RDY		(1u << 12)
#define HALF		HRC7000_FM_RX_SAMPLES
#define DMR_MOD_BIAS	0x01E94A4Au	// a board's DMR value: modulation bytes 0x4A
#define DMR_RF_CONTROL	0x000B0B1Au	// a board's tx_pre_on 1.1 ms and RF TX lead 1.1 ms
#define AIR_RF_CONTROL	0x00040B1Au	// the same with the chip's tx_pre_on 0.4 ms
#define IDLE		0x77u

static uint32_t regs[0x600 / 4];
static uint8_t buf[0xA00];
static hrc7000_t dev;

// The board's memory lent to the session, as the glue lays it: the slot engine's queues
typedef struct {
	hrc7000_air_t a;
	hrc7000_air_buf_t b;
} air_mem_t;
static hrc7000_dmr_t eng;
_Static_assert(sizeof(air_mem_t) <= sizeof(eng.evq), "the session no longer fits the engine's event queue");
// The glue (platform/hrc7000/dmr_glue.c) puts the soft modem in the engine's TX queue at its first aligned address and
// checks the fit for the target. Here pointers are 64-bit and the state larger, so it gets its own aligned memory
static air_softmodem_t sm_mem;
#define A	(&((air_mem_t *)(void *)eng.evq)->a)
#define B	(&((air_mem_t *)(void *)eng.evq)->b)
#define SM	(&sm_mem)

// --- ops ---

static uint32_t now;
static int rf_on, rf_off, pa_arms, lock_depth, lock_max, notifies;
static bool rf_state;
static bool end_poll;	// the modem task preempts the task that ends the transmission, inside the RF-off call

static bool wait_rx, preempt, phys_on, off_queued, lost, starved;	// the board that waits, below
static void rf_task_run(void);
static void op_rf(void *ctx, bool tx)
{
	if (tx) {
		rf_on++;
		phys_on = true;
	} else {
		rf_off++;
		off_queued = true;
	}
	rf_state = tx;
	if (!tx && end_poll) {
		end_poll = false;
		hrc7000_air_poll(A);
	}
	if (!tx && preempt) {
		rf_task_run();
	}
}
static void op_pa_arm(void *ctx) { pa_arms++; }
#if HRC7000_AIR_PCM
static bool poll_before_start;
static const hal_baseband_t *pcm_path(const air_profile_t *p);
#endif
static uint32_t op_now(void *ctx)
{
#if HRC7000_AIR_PCM
	// The modem task can preempt tx_begin even while the modem interrupt sources are masked.
	if (poll_before_start) {
		poll_before_start = false;
		hrc7000_air_poll(A);
	}
#endif
	return now;
}
static void op_lock(void *ctx) { if (++lock_depth > lock_max) lock_max = lock_depth; }
static void op_unlock(void *ctx) { lock_depth--; }
// The chip clears SYS_INTERP_LIST when the CPU writes the bits back; an array can't, so the event hook does it
static void op_notify(void *ctx) { notifies++; REG(C7_SYS_INTERP_LIST) = 0; }

// A board that waits for its RF task (dmr_glue.c, dmr_rfburst.c), as a fake. The RF is physically keyed from rf(true)
// until the task runs the OFF that rf(false) only requested, and a published release completes only when the RF is not
// keyed (the task is the only one that clears it); starved: the task does not run at all, not even for a nudge. preempt: the task runs at once inside each call, as a notification
// from a task or an interrupt's exit does; else it runs when the test says (rf_task_run). lost: the task keeps its
// completion back. order: what ran: 'O' the RF-off, 'R' the release completed, 'F' the receive filter
static uint32_t rel_token, last_token;
static int restores, restore_keyed, restore_copy_on, kicks, norder;
static char rf_order[32];
static void (*in_restore)(void);

static void note(char c)
{
	if (norder < (int)sizeof rf_order - 1) {
		rf_order[norder++] = c;
		rf_order[norder] = 0;
	}
}

static void rf_task_run(void)
{
	if (off_queued) {
		off_queued = false;
		phys_on = false;
		note('O');
	}
	uint32_t t = rel_token;
	if (t != 0 && !phys_on && !lost) {
		rel_token = 0;
		note('R');
		hrc7000_air_rf_released(A, t);
	}
}

static bool op_rx_wait(void *ctx) { return wait_rx; }
static bool op_rx_hold(void *ctx) { return wait_rx && rel_token != 0; }
static void op_rf_release(void *ctx, uint32_t token)
{
	rel_token = last_token = token;
	if (preempt) {
		rf_task_run();
	}
}
// The board looks again: it delivers a completion it holds back, never one for an RF that is still keyed
static void op_rf_kick(void *ctx)
{
	kicks++;
	if (!starved) {
		lost = false;
		rf_task_run();
	}
}
static void op_rx_restore(void *ctx)
{
	restores++;
	restore_keyed += phys_on;
	restore_copy_on += A->copy || REG(C7_WORK_MODE) == C7_WORK_MODE_FM;
	note('F');
	if (in_restore != NULL) {
		in_restore();
	}
}

static const hrc7000_dmr_ops_t ops = {
	.rf = op_rf, .pa_arm = op_pa_arm, .now_us = op_now, .lock = op_lock, .unlock = op_unlock, .notify = op_notify,
	.rx_wait = op_rx_wait, .rx_hold = op_rx_hold, .rf_release = op_rf_release, .rf_kick = op_rf_kick,
	.rx_restore = op_rx_restore,
};

// --- The stub soft modem: every sample it is given, and where it was reset ---

#define GOT_MAX	200000
static int16_t got[GOT_MAX];
static int ngot, nresets, sm_opens;
static int reset_at[4096];
static uint32_t sample_t[0x8000];	// the time each sample value was made (values wrap at 0x8000)
static int bad_times;

uint32_t air_softmodem_rx_fit(const air_profile_t *p, const hal_baseband_t *bb)
{
	return p->sym_rate * 5u <= bb->rx_rate_hz * 3u ? AIR_FIT_RX | AIR_FIT_SOFT : 0;
}

bool air_softmodem_rx_open(air_softmodem_t *m, const air_profile_t *p, uint32_t rate_hz, uint16_t counts_per_khz,
			   uint16_t slope_hz, air_softmodem_out_t out, void *ctx)
{
	memset(m, 0, sizeof(*m));
	m->p = p;
	m->out = out;
	m->ctx = ctx;
	m->rate_hz = rate_hz;
	sm_opens++;
	return rate_hz == HRC7000_AIR_RATE_HZ;
}

bool air_softmodem_rx_path(air_softmodem_t *m, const hal_baseband_t *bb)
{
	m->eq = bb->rx_eq;
	m->eq_n = bb->rx_eq_n;
	m->eq_at = bb->rx_eq_at;
	return bb->rx_eq == NULL || (bb->rx_eq_n && bb->rx_eq_n <= AIR_SOFTMODEM_EQ_MAX && bb->rx_eq_at < bb->rx_eq_n);
}

void air_softmodem_rx_reset(air_softmodem_t *m)
{
	if (nresets < (int)(sizeof(reset_at) / sizeof(reset_at[0]))) {
		reset_at[nresets] = ngot;
	}
	nresets++;
}

// One chunk out per call: its first symbol's time is the first sample's, so the event path is checked too
void air_softmodem_rx(air_softmodem_t *m, const int16_t *samples, uint16_t n, uint32_t t_us)
{
	CHECK(n > 0 && n <= HALF);
	if (sample_t[(uint16_t)samples[0] & 0x7FFFu] != t_us) {
		bad_times++;
	}
	for (uint16_t i = 0; i < n && ngot < GOT_MAX; i++) {
		got[ngot++] = samples[i];
	}
	static const uint8_t hard[1] = { 0 };
	air_chunk_t c = { .t_us = t_us, .nsyms = 1, .sync_at = -1, .hard = hard };
	m->out(&c, m->ctx);
}

// --- Events ---

static air_event_t evs[4096];
static int nevs;

static void on_event(const air_event_t *ev, void *ctx)
{
	CHECK(lock_depth == 0);	// never called with the interrupts held off
	if (nevs < (int)(sizeof(evs) / sizeof(evs[0]))) {
		evs[nevs] = *ev;
		evs[nevs].chunk = NULL;
	}
	nevs++;
}

static int count_ev(uint8_t kind)
{
	int c = 0;
	for (int i = 0; i < nevs && i < (int)(sizeof(evs) / sizeof(evs[0])); i++) {
		c += evs[i].kind == kind;
	}
	return c;
}

// --- The chip ---

static uint16_t gen;	// the next sample value (15 bits)
static uint8_t next_sw = 1;

// The copy fills a half and raises system interrupt bit 14
static void copy_half(void)
{
	now += 32000;
	uint32_t t0 = now - (HALF - 1u) * 125u;
	uint32_t base = C7_FM_RX_AUDIO + (next_sw - 1u) * HALF * 2u;
	for (uint32_t i = 0; i < HALF; i++) {
		uint16_t v = gen;
		gen = (uint16_t)((gen + 1u) & 0x7FFFu);
		buf[base + 2u * i] = (uint8_t)(v >> 8);
		buf[base + 2u * i + 1u] = (uint8_t)v;
		sample_t[v] = t0 + i * 125u;
	}
	REG(C7_FM_ADDR_SW) = next_sw;
	next_sw = next_sw == 1 ? 2 : 1;
	REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
}

static void phy_rdy(void)
{
	REG(C7_SYS_INTERP_LIST) = PHY_RDY;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
}

static void slot(void)
{
	now += 30000;
	hrc7000_air_isr_timeslot(A);
}

static const volatile uint8_t *ram_half(int h) { return &buf[C7_TX_RAM + (h == 0 ? 0x00u : 0x24u)]; }

// The bytes a boundary writes: all but the last, which waits for the next boundary (half_full)
static bool half_bytes(int h, const air_tx_chunk_t *c, int nbytes)
{
	const volatile uint8_t *ram = ram_half(h);
	for (int i = 0; i < nbytes; i++) {
		uint8_t want = IDLE;
		int n = c == NULL ? 0 : c->nsyms;
		if (4 * i + 4 <= n) {
			want = c->syms[i];
		} else if (4 * i < n) {
			uint8_t keep = (uint8_t)(0xFFu << (8 - 2 * (n - 4 * i)));
			want = (uint8_t)((c->syms[i] & keep) | (IDLE & ~keep));
		}
		if (ram[i] != want) {
			return false;
		}
	}
	return true;
}

static bool half_is(int h, const air_tx_chunk_t *c) { return half_bytes(h, c, HRC7000_AIR_HALF_BYTES - 1); }
static bool half_full(int h, const air_tx_chunk_t *c) { return half_bytes(h, c, HRC7000_AIR_HALF_BYTES); }

// The idle slots after the RF TX interrupt: the queue waits, nothing counted
static void lead(void)
{
	uint32_t under = A->st.tx_underruns;
	for (int i = 0; i < HRC7000_AIR_TX_LEAD_SLOTS; i++) {
		slot();
		CHECK(half_full(0, NULL) && half_full(1, NULL));
	}
	CHECK(A->st.tx_underruns == under);
}

static air_tx_chunk_t chunk(int k, uint16_t nsyms, uint8_t flags)
{
	air_tx_chunk_t c;
	memset(&c, 0, sizeof(c));
	c.nsyms = nsyms;
	c.flags = flags;
	for (int i = 0; i < HRC7000_AIR_HALF_BYTES; i++) {
		c.syms[i] = (uint8_t)(k * 37 + i * 5 + 1);
	}
	return c;
}

static air_profile_t prof;

static void setup(void)
{
	memset(regs, 0, sizeof regs);
	memset(buf, 0, sizeof buf);
	memset(&eng, 0x5A, sizeof eng);	// the engine's leftovers: the session must not care
	now = 1000000;
	rf_on = rf_off = pa_arms = lock_depth = lock_max = notifies = 0;
	rf_state = end_poll = false;
	wait_rx = preempt = phys_on = off_queued = lost = starved = false;
	rel_token = last_token = 0;
	restores = restore_keyed = restore_copy_on = kicks = norder = 0;
	rf_order[0] = 0;
	in_restore = NULL;
	ngot = nresets = sm_opens = nevs = bad_times = 0;
	gen = 0;
	next_sw = 1;
	hrc7000_attach(&dev, regs, buf);
	// The chip as DMR receive leaves it
	REG(C7_SYS_INTERP_MASK) = 0x1234u;
	REG(C7_FM_BANDWIDTH) = 0x40u;
	REG(C7_FM_DEV_COEF) = 0x33500u;
	REG(C7_WORK_MODE) = C7_WORK_MODE_DMR;
	REG(C7_RF_MOD_BIAS) = DMR_MOD_BIAS;
	dev.tx_pre_on = 11;
	dev.rf_tx_lead = 11;
	REG(C7_RF_CONTROL) = DMR_RF_CONTROL;
	hrc7000_audio_bits(&dev, C7_AUDIO_FM_PLAY | 1u, 0);
	hrc7000_air_init(A, &dev, &ops, B, SM, NULL);
#if HRC7000_AIR_PCM
	A->tx_path = pcm_path;
#endif

	memset(&prof, 0, sizeof prof);
	prof.sym_rate = 4800;
	prof.levels = 4;
	prof.shape = AIR_SHAPE_C4FM;
	prof.shape_param = 20;
	prof.dev_outer_hz = 1800;
	prof.timing = AIR_TIMING_CONTINUOUS;
	prof.idle = IDLE;
	prof.nsyncs = 1;
	prof.sync[0].nsyms = 24;
}

static bool copy_set_up(void)
{
	return REG(C7_WORK_MODE) == C7_WORK_MODE_FM && REG(C7_FM_BANDWIDTH) == 0 &&
	       REG(C7_SYS_INTERP_MASK) == (C7_SYS_FM_RX | PHY_RDY) && (REG(C7_AUDIO_CONTROL) & C7_AUDIO_FM_PLAY) == 0 &&
	       REG(C7_LAYER2_CONTROL) == 0xC0u && REG(C7_LAYER2_TXRX_CTRL) == 0 && REG(C7_FM_PTT) == 0;
}

static bool dmr_set_up(void)
{
	return REG(C7_WORK_MODE) == C7_WORK_MODE_DMR && REG(C7_FM_BANDWIDTH) == 0x40u && REG(C7_FM_DEV_COEF) == 0x33500u &&
	       REG(C7_SYS_INTERP_MASK) == 0x1234u && REG(C7_LAYER2_TXRX_CTRL) == 0;
}

// Samples got in order, one apart, except right at a reset
static bool continuous(int from)
{
	int r = 0;
	for (int i = from + 1; i < ngot; i++) {
		while (r < nresets && reset_at[r] < i) {
			r++;
		}
		bool at_reset = r < nresets && reset_at[r] == i;
		if (!at_reset && got[i] != (int16_t)((got[i - 1] + 1) & 0x7FFF)) {
			printf("  sample %d: %d after %d\n", i, got[i], got[i - 1]);
			return false;
		}
	}
	return true;
}

// --- Tests ---

static void test_pure(void)
{
	air_profile_t p = { .sym_rate = 4800, .levels = 4, .shape = AIR_SHAPE_RRC, .shape_param = 20,
			    .dev_outer_hz = 1944, .timing = AIR_TIMING_CONTINUOUS };
	CHECK(hrc7000_air_tx_fit(&p) == AIR_FIT_TX);
	p.shape = AIR_SHAPE_C4FM;
	CHECK(hrc7000_air_tx_fit(&p) == (AIR_FIT_TX | AIR_FIT_SHAPE_APPROX));
	p.sym_rate = 2400;
	CHECK(hrc7000_air_tx_fit(&p) == (AIR_FIT_TX | AIR_FIT_SHAPE_APPROX | AIR_FIT_RATE_DOUBLED));
	p.sym_rate = 1200;
	CHECK(hrc7000_air_tx_fit(&p) == 0);
	p.sym_rate = 4800;
	p.timing = AIR_TIMING_TDMA;
	CHECK(hrc7000_air_tx_fit(&p) == 0);
	p.timing = AIR_TIMING_CONTINUOUS;
	p.dev_outer_hz = 7000;
	CHECK((hrc7000_air_tx_fit(&p) & AIR_FIT_DEV_APPROX) != 0);

	// Deviation is linear in the modulation bytes: both scaled, the bias half kept
	p.dev_outer_hz = HRC7000_AIR_DMR_DEV_HZ;
	CHECK(hrc7000_air_mod_bias(&p, DMR_MOD_BIAS) == DMR_MOD_BIAS);
	p.dev_outer_hz = 1800;	// 0x4A * 1800 / 1820 = 73.2 -> 73
	CHECK(hrc7000_air_mod_bias(&p, DMR_MOD_BIAS) == 0x01E94949u);
	p.dev_outer_hz = 2880;	// 117.1 -> 117, 0x21: 52.2 -> 52
	CHECK(hrc7000_air_mod_bias(&p, 0x01E94A21u) == (0x01E90000u | 117u << 8 | 52u));
	p.dev_outer_hz = 6000;	// clamped
	CHECK((hrc7000_air_mod_bias(&p, 0x0000FFFFu) & 0xFFFFu) == 0xFFFFu);
	p.dev_outer_hz = 1;
	CHECK((hrc7000_air_mod_bias(&p, DMR_MOD_BIAS) & 0xFFFFu) == 0x0101u);
}

static void test_tap(void)
{
	setup();
	CHECK(hrc7000_air_tap_start(A));
	CHECK(copy_set_up() && lock_depth == 0);
	CHECK(!hrc7000_air_tap_start(A));
	CHECK(!hrc7000_air_open(A, &prof, AIR_FIT_RX, on_event, NULL));	// one at a time

	// Halves read back in pieces of every size, each sample once, timed
	int16_t out[600];
	uint16_t want = 0;
	bool ok = true, times = true;
	for (int k = 0; k < 40; k++) {
		copy_half();
		uint16_t sizes[3] = { (uint16_t)(1 + k % 7), (uint16_t)(100 + k), 600 };
		for (int s = 0; s < 3; s++) {
			uint32_t t = hrc7000_air_tap_time(A);
			uint16_t n = hrc7000_air_tap_read(A, out, sizes[s]);
			if (n > 0 && t != sample_t[(uint16_t)out[0]]) {
				times = false;
			}
			for (uint16_t i = 0; i < n; i++) {
				ok &= out[i] == (int16_t)want;
				want = (uint16_t)((want + 1u) & 0x7FFFu);
			}
		}
	}
	CHECK(ok && times && want == (uint16_t)(40u * HALF));
	CHECK(A->st.halves == 40 && A->st.overruns == 0);

	// Not read: the ring takes two halves, the third is dropped, and the read after shows the jump by its time
	copy_half();
	copy_half();
	copy_half();
	CHECK(A->st.overruns == 1);
	CHECK(hrc7000_air_tap_read(A, out, 600) == 2 * HALF);
	CHECK(out[0] == (int16_t)want && out[2 * HALF - 1] == (int16_t)((want + 2 * HALF - 1) & 0x7FFF));
	copy_half();
	uint32_t t = hrc7000_air_tap_time(A);
	CHECK(hrc7000_air_tap_read(A, out, 600) == HALF);
	CHECK(out[0] == (int16_t)((want + 3 * HALF) & 0x7FFF) && t == sample_t[(uint16_t)out[0]]);

	// FM_ADDR_SW naming neither half: nothing taken
	REG(C7_FM_ADDR_SW) = 0;
	REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
	CHECK(A->st.no_half == 1 && hrc7000_air_tap_read(A, out, 600) == 0);

	hrc7000_air_tap_stop(A);
	CHECK(dmr_set_up() && lock_depth == 0 && rf_on == 0);
	CHECK((REG(C7_AUDIO_CONTROL) & C7_AUDIO_FM_PLAY) == 0);	// the board's DMR entry sets its own audio paths
	copy_half();
	CHECK(hrc7000_air_tap_read(A, out, 600) == 0);
}

static void test_rx_session(void)
{
	setup();
	CHECK(!hrc7000_air_open(A, &prof, 0, on_event, NULL));
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	CHECK(copy_set_up() && sm_opens == 1 && lock_depth == 0);

	for (int k = 0; k < 30; k++) {
		copy_half();
		if (k % 3 != 2) {
			hrc7000_air_poll(A);
		}
	}
	hrc7000_air_poll(A);
	CHECK(ngot == 30 * HALF && got[0] == 0 && continuous(0) && bad_times == 0);
	CHECK(nresets == 1 && reset_at[0] == 0);	// the first half follows a new set-up
	CHECK(count_ev(AIR_EV_RX) > 0 && count_ev(AIR_EV_RX) == (int)A->st.chunks);

	// The task behind: the ring holds two halves, the third is lost, and the receiver restarts exactly where the
	// samples jump
	copy_half();
	copy_half();
	copy_half();
	hrc7000_air_poll(A);
	CHECK(A->st.overruns == 1 && ngot == 32 * HALF && nresets == 1 && continuous(0));
	copy_half();
	hrc7000_air_poll(A);
	CHECK(ngot == 33 * HALF && nresets == 2 && reset_at[1] == 32 * HALF);
	CHECK(got[32 * HALF] == (int16_t)((33 * HALF) & 0x7FFF) && continuous(0));

	// A restart drops what the ring holds and starts the receiver over at the next half
	copy_half();
	hrc7000_air_rx_restart(A);
	copy_half();
	hrc7000_air_poll(A);
	CHECK(ngot == 34 * HALF && nresets == 3 && reset_at[2] == 33 * HALF && continuous(0));
	CHECK(got[33 * HALF] == (int16_t)((35 * HALF) & 0x7FFF));
	CHECK(bad_times == 0 && lock_max == 1);

	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());
	int before = nevs;
	copy_half();
	hrc7000_air_poll(A);
	CHECK(nevs == before);
}

// Four chunks, the last short: each boundary writes only the half the next slot reads
static void test_tx(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	air_tx_chunk_t c[4] = { chunk(0, 144, 0), chunk(1, 144, 0), chunk(2, 144, 0), chunk(3, 50, AIR_TX_LAST) };
	CHECK(!hrc7000_air_tx_begin(A));	// nothing queued
	CHECK(hrc7000_air_tx_space(A) == HRC7000_AIR_TXQ);
	for (int i = 0; i < 4; i++) {
		CHECK(hrc7000_air_tx_queue(A, &c[i]));
	}
	CHECK(hrc7000_air_tx_space(A) == 0 && !hrc7000_air_tx_queue(A, &c[0]));

	CHECK(hrc7000_air_tx_begin(A));
	CHECK(REG(C7_WORK_MODE) == C7_WORK_MODE_PHY && REG(C7_LAYER2_CONTROL) == 0x82u && REG(C7_AUDIO_BUFFER_CLR) == 3);
	CHECK(REG(C7_RF_MOD_BIAS) == 0x01E94949u && REG(C7_RF_CONTROL) == AIR_RF_CONTROL);
	// A board that sets its lead in tx() (a retune during the transmission): the chip's tx_pre_on stays
	hrc7000_set_rf_tx_lead(&dev, 16);
	CHECK(REG(C7_RF_CONTROL) == 0x0004101Au);
	hrc7000_set_rf_tx_lead(&dev, 11);
	CHECK(half_is(0, NULL) && half_is(1, NULL));
	CHECK(!hrc7000_air_tx_begin(A) && hrc7000_air_tx_active(A));
	uint32_t t_begin = now;

	// Halves while the chip sends: ignored, not counted lost
	copy_half();
	CHECK(A->st.halves == 0 && A->st.overruns == 0);

	// A boundary before the RF TX interrupt: idle, the queue waits
	REG(C7_LAYER2_TXRX_CTRL) = 0;
	now = t_begin + 10000;
	hrc7000_air_isr_timeslot(A);
	CHECK(half_full(0, NULL) && half_full(1, NULL) && REG(C7_LAYER2_TXRX_CTRL) == 0x80u);
	CHECK(hrc7000_air_tx_space(A) == 0);

	// The RF TX interrupt keys the RF once, then idle slots while the RF chain comes up
	hrc7000_air_isr_rftx(A);
	hrc7000_air_isr_rftx(A);
	CHECK(rf_on == 1 && pa_arms == 1 && rf_state);
	lead();
	CHECK(hrc7000_air_tx_space(A) == 0);
	uint32_t slots0 = A->st.tx_slots;
	int h = A->half, g = h ^ 1;	// the idle slots moved which half comes first

	// Each boundary writes the half the next slot reads, its last byte at the boundary after
	slot();
	uint32_t b1 = now;
	CHECK(half_is(h, &c[0]) && !half_full(h, &c[0]) && half_full(g, NULL));
	// The same boundary's PHY_RDY: nothing more
	now += 800;
	phy_rdy();
	CHECK(A->st.tx_slots == slots0 + 1);

	slot();
	CHECK(half_is(g, &c[1]) && half_full(h, &c[0]));
	slot();
	CHECK(half_is(h, &c[2]) && half_full(g, &c[1]));
	slot();
	CHECK(half_is(g, &c[3]) && half_full(h, &c[2]));	// the last one padded with idle
	CHECK(rf_state && rf_off == 0);
	slot();
	CHECK(half_is(h, NULL) && half_full(g, &c[3]) && rf_state);	// the tail: idle while the last chunk leaves the air
	CHECK(A->st.tx_slots == slots0 + 5 && A->st.tx_underruns == 0);
	slot();
	CHECK(!rf_state && rf_off == 1 && !hrc7000_air_tx_active(A));
	CHECK(REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL && copy_set_up());

	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_STARTED) == 1 && count_ev(AIR_EV_TX_SPACE) == 1 && count_ev(AIR_EV_TX_DONE) == 1);	// in a row: one
	CHECK(count_ev(AIR_EV_TX_UNDERRUN) == 0);
	CHECK(evs[0].kind == AIR_EV_TX_STARTED && evs[0].t_us == b1 + 5000u + 104u);
	CHECK(evs[nevs - 1].kind == AIR_EV_TX_DONE);

	// Receiving again, the receiver restarted
	int resets = nresets;
	copy_half();
	hrc7000_air_poll(A);
	CHECK(ngot == HALF && nresets == resets + 1 && lock_depth == 0);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up() && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL);
}

static void test_underrun_and_end(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_TX, on_event, NULL));	// transmit only: no copy set-up
	CHECK(REG(C7_WORK_MODE) == C7_WORK_MODE_DMR && (REG(C7_AUDIO_CONTROL) & C7_AUDIO_FM_PLAY) == 0);
	air_tx_chunk_t c0 = chunk(0, 144, 0), c1 = chunk(1, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	lead();
	slot();
	CHECK(half_is(0, &c0));
	slot();
	CHECK(half_is(1, NULL) && half_full(0, &c0) && A->st.tx_underruns == 1);
	slot();
	CHECK(half_is(0, NULL) && A->st.tx_underruns == 2);
	CHECK(hrc7000_air_tx_queue(A, &c1));
	slot();
	CHECK(half_is(1, &c1));
	hrc7000_air_tx_end(A);	// nothing queued: ends with what went
	CHECK(hrc7000_air_tx_space(A) == 0 && !hrc7000_air_tx_queue(A, &c0));
	slot();
	CHECK(half_is(0, NULL) && rf_state);
	slot();
	CHECK(!rf_state && !hrc7000_air_tx_active(A));
	CHECK(REG(C7_WORK_MODE) == C7_WORK_MODE_FM && REG(C7_LAYER2_CONTROL) == 0xC0u);	// no copy: out of the PHY
	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_UNDERRUN) == 1 && count_ev(AIR_EV_TX_SPACE) == 2 && count_ev(AIR_EV_TX_DONE) == 1);
	int order[5] = { AIR_EV_TX_STARTED, AIR_EV_TX_SPACE, AIR_EV_TX_UNDERRUN, AIR_EV_TX_SPACE, AIR_EV_TX_DONE };
	bool in_order = nevs == 5;
	for (int i = 0; i < 5 && in_order; i++) {
		in_order = evs[i].kind == order[i];
	}
	CHECK(in_order);

	// tx_end with a chunk queued makes it the last
	nevs = 0;
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_queue(A, &c1));
	hrc7000_air_tx_end(A);
	CHECK(hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	lead();
	slot();
	slot();
	CHECK(half_is(1, &c1));
	slot();
	slot();
	CHECK(!rf_state);
	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_DONE) == 1 && count_ev(AIR_EV_TX_UNDERRUN) == 0);
	hrc7000_air_close(A, true);
}

// The modem task preempts an abort from another task: lock() masks only the modem interrupts. The poll inside the
// abort's chip writes must not take the half-stopped transmission for a stall (TX_DONE twice, the first as failed)
static bool crit_poll;
static uint32_t crit_enter(void)
{
	if (crit_poll) {
		int depth = lock_depth;	// the modem task's own context: it holds no lock
		crit_poll = false;
		lock_depth = 0;
		hrc7000_air_poll(A);
		lock_depth = depth;
	}
	return 0;
}
static void crit_exit(uint32_t s) { (void)s; }

static void test_abort_preempted(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	for (int i = 0; i < 8; i++) {	// keyed past the no-key limit, the slot clock running
		CHECK(hrc7000_air_tx_queue(A, &c0));
		slot();
		hrc7000_air_poll(A);
	}
	CHECK(rf_state && hrc7000_air_tx_active(A));
	int done = count_ev(AIR_EV_TX_DONE);
	uint32_t stalls = A->st.stalls;
	hrc7000_set_crit(&dev, crit_enter, crit_exit);
	crit_poll = true;
	hrc7000_air_tx_abort(A);
	CHECK(!crit_poll);	// the poll ran inside the abort
	hrc7000_set_crit(&dev, NULL, NULL);
	hrc7000_air_poll(A);
	CHECK(!rf_state && !hrc7000_air_tx_active(A) && A->st.stalls == stalls);
	CHECK(count_ev(AIR_EV_TX_DONE) == done + 1 && evs[nevs - 1].kind == AIR_EV_TX_DONE && evs[nevs - 1].arg == 0);
	hrc7000_air_close(A, true);
}

static void test_abort_watchdog_suspend(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	air_tx_chunk_t c0 = chunk(0, 144, 0);

	// Abort mid-transmission: the RF off now, the bytes back, TX_DONE
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	slot();
	hrc7000_air_tx_abort(A);
	CHECK(!rf_state && !hrc7000_air_tx_active(A) && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL && copy_set_up());
	CHECK(hrc7000_air_tx_space(A) == 0 && !hrc7000_air_tx_queue(A, &c0));	// the queue is closed until its TX_DONE is out
	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_DONE) == 1 && evs[nevs - 1].arg == 0);	// a normal end
	CHECK(hrc7000_air_tx_space(A) == HRC7000_AIR_TXQ);

	// Never keyed (no RF TX interrupt): dropped after 200 ms
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	slot();
	hrc7000_air_poll(A);
	CHECK(hrc7000_air_tx_active(A));
	now += 200000;
	hrc7000_air_poll(A);
	CHECK(!hrc7000_air_tx_active(A) && A->st.stalls == 1 && rf_on == 1 && count_ev(AIR_EV_TX_DONE) == 2);
	CHECK(evs[nevs - 1].kind == AIR_EV_TX_DONE && evs[nevs - 1].arg == 1);	// a stall's end: the path failed

	// Keyed, then the slot clock stops: dropped after 200 ms
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	slot();
	now += 199000;
	hrc7000_air_poll(A);
	CHECK(rf_state);
	now += 2000;
	hrc7000_air_poll(A);
	CHECK(!rf_state && A->st.stalls == 2 && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL);

	// The board leaves DMR under the session: the transmission ends, nothing taken until it is back
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	slot();
	CHECK(REG(C7_RF_CONTROL) == AIR_RF_CONTROL);
	hrc7000_air_suspend(A);
	CHECK(!rf_state && !hrc7000_air_tx_active(A) && REG(C7_RF_CONTROL) == DMR_RF_CONTROL);
	CHECK(!hrc7000_air_tx_queue(A, &c0) || !hrc7000_air_tx_begin(A));
	hrc7000_air_tx_abort(A);
	REG(C7_WORK_MODE) = 0x55;	// the board's FM set-up
	uint32_t halves = A->st.halves;
	copy_half();
	CHECK(A->st.halves == halves);
	hrc7000_air_resume(A);
	CHECK(copy_set_up());
	int resets = nresets;
	copy_half();
	hrc7000_air_poll(A);
	CHECK(A->st.halves == halves + 1 && nresets == resets + 1);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up() && lock_depth == 0);
}

// The handoff after a transmission with a board that waits for its RF task (ops rx_wait): the RF-off runs, then the
// receive filter, then the copy, then TX_DONE, for every way a transmission ends and whenever the RF task runs
enum { END_LAST, END_ABORT, END_STALL, END_NO_KEY, ENDS };

// A session opened with the RF off: its receive filter written once, before the copy. The counts then start over
static void open_idle(void)
{
	restores = 0;
	norder = 0;
	rf_order[0] = 0;
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	CHECK(restores == 1 && restore_keyed == 0 && restore_copy_on == 0 && A->copy);
	restores = 0;
	norder = 0;
	rf_order[0] = 0;
}

static void tx_to_end(int how)
{
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	if (how != END_NO_KEY) {
		hrc7000_air_isr_rftx(A);
	}
	slot();
	switch (how) {
	case END_LAST:
		hrc7000_air_tx_end(A);
		for (int i = 0; i < 8 && hrc7000_air_tx_active(A); i++) {
			slot();
		}
		break;
	case END_ABORT:
		hrc7000_air_tx_abort(A);
		break;
	default:	// the slot clock stops, or the key never came
		now += 201000;
		hrc7000_air_poll(A);
		break;
	}
}

// The handoff is open: the RF is as given, nothing received, no half taken, no new key-up. TX_DONE did not wait: the
// core's TX off, and its time-out's, follows it
static void check_held(bool keyed, int base_restores, int base_done)
{
	hrc7000_air_poll(A);
	CHECK(!hrc7000_air_tx_active(A) && A->copy_wait && !A->copy && !copy_set_up() && restores == base_restores &&
	      phys_on == keyed);
	CHECK(count_ev(AIR_EV_TX_DONE) == base_done + 1);
	uint32_t halves = A->st.halves;
	copy_half();
	CHECK(A->st.halves == halves);
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && !hrc7000_air_tx_begin(A));	// not while the last RF-off is unconfirmed
	hrc7000_air_tx_abort(A);	// the refused start's data goes
}

static void check_done(uint8_t stalled)
{
	CHECK(restores == 1 && restore_keyed == 0 && restore_copy_on == 0 && !phys_on);
	CHECK(A->copy && copy_set_up() && !A->copy_wait && A->handoff == 0);
	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_DONE) == 1 && evs[nevs - 1].kind == AIR_EV_TX_DONE && evs[nevs - 1].arg == stalled);
}

static void test_handoff_order(void)
{
	for (int how = 0; how < ENDS; how++) {
		for (int pre = 0; pre < 2; pre++) {	// the RF task runs later, or preempts every call
			setup();
			wait_rx = true;
			preempt = pre;
			open_idle();
			tx_to_end(how);
			bool keyed = how != END_NO_KEY;
			if (!pre) {
				check_held(keyed, 0, 0);
				rf_task_run();
			}
			// RF-off, then the release's filter, then the copy: the filter with the RF not keyed and no copy yet
			CHECK(strcmp(rf_order, keyed ? "ORF" : "RF") == 0);
			check_done(how == END_STALL || how == END_NO_KEY);
			copy_half();
			CHECK(A->st.halves == 1);
			hrc7000_air_close(A, true);
			CHECK(dmr_set_up() && lock_depth == 0);
		}
	}
	// A board that does not wait resumes the copy and sends TX_DONE as before, with no filter
	setup();
	open_idle();
	tx_to_end(END_ABORT);
	hrc7000_air_poll(A);
	CHECK(A->copy && copy_set_up() && !A->copy_wait && restores == 0 && count_ev(AIR_EV_TX_DONE) == 1 && rel_token == 0);
	hrc7000_air_close(A, true);
}

// The RF-off not run for longer than the nudge's period: the copy keeps waiting, the RF stays keyed, the chip is not
// touched, and a pending shutdown is not taken for a lost completion; then the task runs
static void test_handoff_delay(void)
{
	setup();
	wait_rx = true;
	open_idle();
	starved = true;
	tx_to_end(END_ABORT);
	check_held(true, 0, 0);
	for (int ms = 1; ms <= 5; ms++) {
		now += 101000;
		hrc7000_air_poll(A);
		CHECK(A->copy_wait && !A->copy && restores == 0 && phys_on && rel_token != 0 && strcmp(rf_order, "") == 0);
		CHECK(A->st.rf_off_kicks == (uint32_t)ms && kicks == ms);
	}
	CHECK(count_ev(AIR_EV_TX_DONE) == 1);	// delivered at the stop, however long the RF task takes
	starved = false;
	rf_task_run();
	CHECK(strcmp(rf_order, "ORF") == 0);
	check_done(0);
	hrc7000_air_close(A, true);
}

// The RF is off but the task's completion did not come: the nudge delivers it, no earlier than the period, with the filter
// and the copy in their order
static void test_handoff_lost_completion(void)
{
	setup();
	wait_rx = true;
	open_idle();
	lost = true;
	tx_to_end(END_ABORT);
	CHECK(!phys_on || off_queued);
	rf_task_run();			// the OFF runs, the completion is held back
	CHECK(!phys_on && strcmp(rf_order, "O") == 0 && A->copy_wait && !A->copy && restores == 0);
	now += 99000;
	hrc7000_air_poll(A);
	CHECK(A->copy_wait && kicks == 0);
	now += 2000;
	hrc7000_air_poll(A);
	CHECK(kicks == 1 && strcmp(rf_order, "ORF") == 0);
	check_done(0);
	hrc7000_air_close(A, true);
}

// The receive copy never starts on a keyed RF: a suspend and resume, or a close and open, with the RF-off still
// unconfirmed, wait for it like the end of the transmission did (ops rx_hold)
static void test_handoff_restart(void)
{
	for (int how = 0; how < 2; how++) {
		setup();
		wait_rx = true;
		open_idle();
		tx_to_end(END_ABORT);
		CHECK(phys_on && rel_token != 0);
		if (how == 0) {
			hrc7000_air_suspend(A);
			REG(C7_WORK_MODE) = 0x55;	// the board's own mode set-up
			hrc7000_air_resume(A);
		} else {
			hrc7000_air_close(A, true);
			CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
		}
		CHECK(!A->copy && A->copy_wait && !copy_set_up() && restores == 0 && phys_on);
		rf_task_run();
		CHECK(strcmp(rf_order, "ORF") == 0 && restores == 1 && restore_keyed == 0 && restore_copy_on == 0);
		CHECK(A->copy && copy_set_up() && !A->copy_wait);
		hrc7000_air_close(A, true);
	}
	// Nothing to wait for: the copy starts at once
	setup();
	wait_rx = true;
	open_idle();
	CHECK(A->copy && copy_set_up() && !A->copy_wait);
	hrc7000_air_suspend(A);
	hrc7000_air_resume(A);
	CHECK(A->copy && !A->copy_wait && restores == 1);	// the filter is written again at a resume, the RF being off
	hrc7000_air_close(A, true);
}

static void in_restore_repeat(void) { hrc7000_air_rf_released(A, last_token); }
static void in_restore_close(void) { hrc7000_air_close(A, true); }
static void in_restore_suspend(void) { hrc7000_air_suspend(A); }

// Stale, repeated, cancelled and concurrent completions
static void test_handoff_cancel(void)
{
	// A repeated completion and a handler that starts again inside the restore: one filter write, one copy
	setup();
	wait_rx = true;
	open_idle();
	tx_to_end(END_ABORT);
	uint32_t token = last_token;
	in_restore = in_restore_repeat;
	rf_task_run();
	in_restore = NULL;
	check_done(0);
	hrc7000_air_rf_released(A, token);
	CHECK(restores == 1);
	// The next transmission: its own token, the old one does nothing, the new RF-off waits as before
	tx_to_end(END_ABORT);
	CHECK(last_token != token && A->handoff == last_token);
	hrc7000_air_rf_released(A, token);
	check_held(true, 1, 1);
	CHECK(restores == 1);
	rf_task_run();
	CHECK(restores == 2 && A->copy);
	hrc7000_air_close(A, true);

	// Closed while waiting: nothing comes back, no TX_DONE for a session that ended
	setup();
	wait_rx = true;
	open_idle();
	tx_to_end(END_ABORT);
	token = last_token;
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up() && !A->copy_wait && A->handoff == 0);
	rf_task_run();
	hrc7000_air_rf_released(A, token);
	CHECK(restores == 0 && !A->copy && dmr_set_up());

	// Closed and opened again: the old session's token does nothing to the new session's wait
	open_idle();
	tx_to_end(END_ABORT);
	CHECK(last_token != token);
	hrc7000_air_rf_released(A, token);
	CHECK(restores == 0 && A->copy_wait && !A->copy && phys_on);
	rf_task_run();
	CHECK(restores == 1 && A->copy);
	hrc7000_air_close(A, true);

	// The session closes inside the restore: no copy comes on for a closed session
	setup();
	wait_rx = true;
	open_idle();
	tx_to_end(END_ABORT);
	in_restore = in_restore_close;
	rf_task_run();
	in_restore = NULL;
	CHECK(restores == 1 && !A->copy && !A->open && dmr_set_up() && count_ev(AIR_EV_TX_DONE) == 0);

	// The chip leaves DMR while waiting: TX_DONE goes out, the late completion does not bring the copy back, and the
	// resume after it does. The same inside the restore
	for (int inside = 0; inside < 2; inside++) {
		setup();
		wait_rx = true;
		open_idle();
		tx_to_end(END_ABORT);
		token = last_token;
		if (inside) {
			in_restore = in_restore_suspend;
			rf_task_run();
			in_restore = NULL;
		} else {
			hrc7000_air_suspend(A);
			rf_task_run();
			hrc7000_air_rf_released(A, token);
		}
		hrc7000_air_poll(A);
		CHECK(restores == (inside ? 1 : 0) && !A->copy && A->suspended && !A->copy_wait && count_ev(AIR_EV_TX_DONE) == 1);
		REG(C7_WORK_MODE) = 0x55;
		hrc7000_air_resume(A);
		CHECK(copy_set_up() && A->copy);
		hrc7000_air_close(A, true);
	}
}

// A refused start leaves nothing behind (the session suspended, or the board's own refusal): the next transmission
// sends its own data only and does not end on the refused one's last chunk. A refusal while one transmits takes nothing
static void test_refused_start(void)
{
	air_tx_chunk_t old = chunk(9, 144, AIR_TX_LAST), c0 = chunk(1, 144, 0), c1 = chunk(2, 144, AIR_TX_LAST);

	for (int board = 0; board < 2; board++) {
		setup();
		CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
		CHECK(hrc7000_air_tx_queue(A, &old));
		hrc7000_air_suspend(A);
		if (board) {
			CHECK(!hrc7000_air_tx_begin_in(A, hrc7000_air_session(A), false));
		} else {
			CHECK(!hrc7000_air_tx_begin(A));
		}
		hrc7000_air_resume(A);
		CHECK(copy_set_up() && rf_on == 0);
		uint32_t halves = A->st.halves;
		copy_half();
		hrc7000_air_poll(A);
		CHECK(A->st.halves == halves + 1);
		CHECK(hrc7000_air_tx_space(A) == HRC7000_AIR_TXQ);
		CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_queue(A, &c1) && hrc7000_air_tx_begin(A));
		CHECK(!hrc7000_air_tx_begin(A));
		CHECK(!hrc7000_air_tx_begin_in(A, hrc7000_air_session(A), false));
		CHECK(hrc7000_air_tx_space(A) == 0);	// the last chunk is still queued
		hrc7000_air_isr_rftx(A);
		lead();
		slot();
		CHECK(half_is(0, &c0));
		slot();
		CHECK(half_is(1, &c1));
		slot();
		slot();
		CHECK(!rf_state && !hrc7000_air_tx_active(A));
		hrc7000_air_poll(A);
		CHECK(count_ev(AIR_EV_TX_DONE) == 1 && evs[nevs - 1].arg == 0 && count_ev(AIR_EV_TX_UNDERRUN) == 0);
		hrc7000_air_close(A, true);
	}
}

// An old session's refusal or start that arrives after the session was closed and another opened and filled
static void test_delayed_refusal(void)
{
	air_tx_chunk_t c = chunk(4, 144, 0);

	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	uint32_t old = hrc7000_air_session(A);
	hrc7000_air_close(A, true);
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	CHECK(hrc7000_air_session(A) != old && hrc7000_air_tx_queue(A, &c));
	hrc7000_air_suspend(A);	// the new session is not ready: a refusal of its own would drop its chunk
	CHECK(!hrc7000_air_tx_begin_in(A, old, false));
	CHECK(!hrc7000_air_tx_begin_in(A, old, true));
	CHECK(hrc7000_air_tx_space(A) == HRC7000_AIR_TXQ - 1);
	hrc7000_air_resume(A);
	CHECK(!hrc7000_air_tx_begin_in(A, old, true));	// nor does it start the new session's transmission
	CHECK(!hrc7000_air_tx_active(A) && hrc7000_air_tx_space(A) == HRC7000_AIR_TXQ - 1);
	CHECK(hrc7000_air_tx_begin_in(A, hrc7000_air_session(A), true));
	hrc7000_air_isr_rftx(A);
	lead();
	slot();
	CHECK(half_is(0, &c));
	hrc7000_air_close(A, true);
}

// A copy request lost for good (modem-hrc7000.md 3.3): the line stays high and no half ever comes. After 200 ms with no
// half the poll clears the request, sets the copy up again and counts it; receive goes on at a gap. Not while halves
// come, while transmitting (no copy), suspended or closed
static void test_copy_watchdog(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	for (int k = 0; k < 20; k++) {
		copy_half();
		now += 5000;
		hrc7000_air_poll(A);
	}
	CHECK(A->st.copy_restarts == 0 && ngot == 20 * HALF && nresets == 1);

	// The request taken but its line left high: no interrupt from here on
	REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
	REG(C7_WORK_MODE) = 0x55;	// to see the set-up written again
	now += 199000 - 5000;
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 0 && REG(C7_WORK_MODE) == 0x55);
	now += 2000;
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 1 && copy_set_up() && REG(C7_SYS_INTERP_CLEAR) == (C7_SYS_FM_RX | PHY_RDY));
	CHECK(lock_depth == 0 && lock_max == 1);
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 1);	// the timer starts over at the set-up
	REG(C7_SYS_INTERP_LIST) = 0;

	// Receive back: the next half starts the receiver over
	int resets = nresets, got_before = ngot;
	for (int k = 0; k < 10; k++) {
		copy_half();
		hrc7000_air_poll(A);
	}
	CHECK(ngot == got_before + 10 * (int)HALF && nresets == resets + 1 && reset_at[resets] == got_before);
	CHECK(A->st.copy_restarts == 1 && bad_times == 0);

	// Copy interrupts that yield no half (FM_ADDR_SW naming neither): no proof of receive, so the watchdog still fires
	uint32_t no_half = A->st.no_half, halves = A->st.halves;
	for (int k = 0; k < 6; k++) {
		now += 32000;
		REG(C7_FM_ADDR_SW) = 0;
		REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
		hrc7000_air_isr_sys(A);
		REG(C7_SYS_INTERP_LIST) = 0;
		hrc7000_air_poll(A);
		CHECK(A->st.copy_restarts == 1);	// 192 ms since the last half
	}
	now += 32000;
	REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
	hrc7000_air_poll(A);
	CHECK(A->st.no_half == no_half + 7 && A->st.halves == halves && A->st.copy_restarts == 2 && copy_set_up());
	got_before = ngot;
	resets = nresets;
	copy_half();
	hrc7000_air_poll(A);
	CHECK(ngot == got_before + (int)HALF && nresets == resets + 1 && A->st.copy_restarts == 2);

	// The task behind (ring full): halves still come, only dropped, so no restart
	for (int k = 0; k < 10; k++) {
		copy_half();
	}
	hrc7000_air_poll(A);
	CHECK(A->st.overruns > 0 && A->st.copy_restarts == 2);

	// Transmitting: no copy, so nothing to watch, the slots keep the TX alive
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	for (int k = 0; k < 12; k++) {
		slot();
		if (hrc7000_air_tx_space(A) > 0) {
			hrc7000_air_tx_queue(A, &c0);
		}
		hrc7000_air_poll(A);
	}
	CHECK(hrc7000_air_tx_active(A) && A->st.copy_restarts == 2 && A->st.stalls == 0);
	hrc7000_air_tx_abort(A);
	CHECK(copy_set_up());
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 2);

	// Suspended: the chip is not in the copy
	hrc7000_air_suspend(A);
	REG(C7_WORK_MODE) = 0x55;
	now += 1000000;
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 2 && REG(C7_WORK_MODE) == 0x55);
	hrc7000_air_resume(A);
	now += 150000;
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 2);
	copy_half();
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 2);

	// Closed: nothing
	hrc7000_air_close(A, true);
	now += 1000000;
	hrc7000_air_poll(A);
	CHECK(dmr_set_up() && A->st.copy_restarts == 2);

	// The tap too (the glue polls it the same way)
	CHECK(hrc7000_air_tap_start(A));
	now += 201000;
	hrc7000_air_poll(A);
	CHECK(A->st.copy_restarts == 1 && copy_set_up());
	copy_half();
	int16_t tb[HALF];
	CHECK(hrc7000_air_tap_read(A, tb, HALF) == HALF);
	hrc7000_air_tap_stop(A);
	CHECK(dmr_set_up() && lock_depth == 0);
}

// Close mid-transmission, open again, then the DMR engine on the same memory
static void test_open_close_dmr(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	slot();
	hrc7000_air_close(A, true);
	CHECK(!rf_state && dmr_set_up() && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL);
	hrc7000_air_poll(A);
	CHECK(count_ev(AIR_EV_TX_DONE) == 0);	// the session is over: nothing goes out
	slot();
	CHECK(A->st.tx_slots == 1);

	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX, on_event, NULL));
	CHECK(copy_set_up() && hrc7000_air_tx_queue(A, &c0));
	CHECK(!hrc7000_air_tx_begin(A));	// receive-only fit
	hrc7000_air_tx_abort(A);
	int from = ngot;
	copy_half();
	hrc7000_air_poll(A);
	CHECK(ngot == from + (int)HALF);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());

	// The board gives the queues back: the engine runs and receives as before
	eng.evq_head = eng.evq_tail = 0;
	eng.txq_head = eng.txq_tail = 0;
	hrc7000_dmr_init(&eng, &dev, &ops);
	hrc7000_dmr_run(&eng);
	CHECK(REG(C7_LAYER2_CONTROL) == 0xC0u && REG(C7_LAYER2_SLOTON) == 0x05u);
	for (int i = 0; i < 12; i++) {
		buf[C7_RX_RAM + i] = (uint8_t)(0x10 + i);
	}
	now += 30000;
	hrc7000_dmr_isr_timeslot(&eng, false);
	// A voice LC header: burst type 1, CC 3, MS sync, chip slot 1
	REG(C7_RX_TYPE_INFO) = 1u << 8 | 3u << 4 | 2u | 1u << 19;
	REG(C7_SYS_INTERP_LIST) = 1u << 3;
	hrc7000_dmr_isr_sys(&eng);
	REG(C7_SYS_INTERP_LIST) = 0;
	dmr_event_t ev;
	dmr_burst_t b;
	int bursts = 0;
	while (hrc7000_dmr_pop(&eng, &ev, &b)) {
		if (ev.kind == DMR_EV_BURST_RX) {
			bursts++;
			CHECK(b.kind == DMR_BURST_VOICE_LC_HEADER && b.cc == 3 && b.lc[0] == 0x10);
		}
	}
	if (bursts != 1) {
		printf("  dmr: rx_lc_header %u unusable %u crc %u ticks %u\n", (unsigned)eng.st.rx_lc_header,
		       (unsigned)eng.st.rx_unusable, (unsigned)eng.st.rx_crc_err, (unsigned)eng.st.ticks);
	}
	CHECK(bursts == 1);
	hrc7000_dmr_halt(&eng);
}

// Interrupts and task calls in any order: every sample at most once and in order, a jump only at a receiver restart,
// the RF never keyed outside a transmission, every transmission ending in one TX_DONE, the lock always let go
static void test_fuzz(void)
{
	fuzz_t f;
	fuzz_init(&f, 0xA1C7);
	long iters = fuzz_iters(200);
	int begun = 0;
	bool rf_ok = true, locks_ok = true;

	for (long it = 0; it < iters; it++) {
		setup();
		begun = 0;
		CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
		for (int step = 0; step < 400; step++) {
			uint32_t op = fuzz_below(&f, 12);
			air_tx_chunk_t c = chunk((int)step, (uint16_t)(1 + fuzz_below(&f, 144)), 0);
			switch (op) {
			case 0: case 1: case 2:
				copy_half();
				break;
			case 3:
				hrc7000_air_poll(A);
				break;
			case 4:
				now += fuzz_below(&f, 40000);
				hrc7000_air_isr_timeslot(A);
				break;
			case 5:
				now += fuzz_below(&f, 2000);
				phy_rdy();
				break;
			case 6:
				hrc7000_air_isr_rftx(A);
				break;
			case 7:
				if (fuzz_below(&f, 8) == 0) {
					c.flags = AIR_TX_LAST;
				}
				hrc7000_air_tx_queue(A, &c);
				break;
			case 8:
				begun += hrc7000_air_tx_begin(A);
				break;
			case 9:
				if (fuzz_below(&f, 4) == 0) {
					hrc7000_air_tx_end(A);
				}
				break;
			case 10:
				if (fuzz_below(&f, 16) == 0) {
					hrc7000_air_tx_abort(A);
				} else if (fuzz_below(&f, 16) == 0) {
					hrc7000_air_rx_restart(A);
				}
				break;
			default:
				now += fuzz_below(&f, 100000);
				break;
			}
			rf_ok &= !rf_state || hrc7000_air_tx_active(A);
			locks_ok &= lock_depth == 0;
		}
		hrc7000_air_tx_abort(A);
		hrc7000_air_poll(A);
		CHECK(continuous(0) && bad_times == 0);
		CHECK(count_ev(AIR_EV_TX_DONE) == begun && count_ev(AIR_EV_TX_STARTED) <= begun);
		CHECK(!rf_state && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_RF_CONTROL) == DMR_RF_CONTROL);
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up());
		if (failures != 0) {
			printf("  fuzz iteration %ld\n", it);
			break;
		}
	}
	CHECK(rf_ok && locks_ok);
}

// The task that ends a transmission is preempted by the modem task with a watchdog due: one end, one RF off, one
// TX_DONE. Then receive is back, and the next transmission goes out and ends as any other
static void end_once(void (*key)(void), uint32_t stall_us, bool (*next)(void))
{
	key();
	CHECK(rf_state && hrc7000_air_tx_active(A));
	int done = count_ev(AIR_EV_TX_DONE), offs = rf_off;
	uint32_t stalls = A->st.stalls;
	now += stall_us;
	end_poll = true;
	hrc7000_air_tx_abort(A);
	CHECK(!end_poll);	// the poll ran inside the abort
	hrc7000_air_poll(A);
	hrc7000_air_tx_abort(A);	// ended already
	CHECK(!rf_state && !hrc7000_air_tx_active(A) && rf_off == offs + 1 && A->st.stalls == stalls);
	CHECK(count_ev(AIR_EV_TX_DONE) == done + 1 && evs[nevs - 1].arg == 0);
	CHECK(copy_set_up());
	uint32_t halves = A->st.halves;
	copy_half();
	CHECK(A->st.halves == halves + 1);
	int ons = rf_on;
	CHECK(next() && rf_on == ons + 1 && !rf_state && count_ev(AIR_EV_TX_DONE) == done + 2);
	CHECK(copy_set_up());
}

static void phy_key(void)
{
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &c0) && hrc7000_air_tx_begin(A));
	hrc7000_air_isr_rftx(A);
	slot();
}

static bool phy_over(void)
{
	air_tx_chunk_t c0 = chunk(1, 144, AIR_TX_LAST);
	if (!hrc7000_air_tx_queue(A, &c0) || !hrc7000_air_tx_begin(A)) return false;
	hrc7000_air_isr_rftx(A);
	for (int i = 0; i < 12 && hrc7000_air_tx_active(A); i++) {
		slot();
		hrc7000_air_poll(A);
	}
	return !hrc7000_air_tx_active(A);
}

static void test_end_once(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, AIR_FIT_RX | AIR_FIT_TX, on_event, NULL));
	end_once(phy_key, 201000, phy_over);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());
}

#if HRC7000_AIR_PCM
#include "air/air_syms.h"
static void pcm_request(unsigned sw, bool poll)
{
	now += 32000;
	REG(C7_FM_ADDR_SW) = sw;
	REG(C7_SYS_INTERP_LIST) = 1u << 15;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
	if (poll) hrc7000_air_poll(A);
}

static const hal_baseband_t *pcm_path(const air_profile_t *p)
{
	static const hal_baseband_t path = {
		.tx_rate_hz = 24000, .tx_hi_hz = 3000, .tx_counts_per_khz = 1500,
	};
	return &path;
}

static void test_pcm(void)
{
	// Poll just before the start time is recorded. The old time belongs to a previous session.
	setup();
	now = 372000000u;
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
	air_tx_chunk_t first = chunk(0, 144, 0);
	CHECK(hrc7000_air_tx_queue(A, &first));
	poll_before_start = true;
	CHECK(hrc7000_air_tx_begin(A) && !poll_before_start);
	CHECK(hrc7000_air_tx_active(A) && !A->st.stalls && count_ev(AIR_EV_TX_DONE) == 0);
	CHECK((REG(C7_AUDIO_CONTROL) & 1u) && REG(C7_FM_PTT) == 1);
	hrc7000_air_tx_abort(A);
	CHECK(!rf_state && REG(C7_FM_PTT) == 0);
	hrc7000_air_close(A, true);

	for (unsigned mode = 0; mode < 3; mode++) {
		setup();
		if (mode) {
			prof.shape = AIR_SHAPE_RRC;
			prof.shaper = 1;
			prof.sym_rate = mode == 1 ? 2400 : 4800;
			prof.dev_outer_hz = mode == 1 ? 1050 : 2400;
		}
		uint32_t fit = hrc7000_air_tx_fit(&prof);
		CHECK(fit == AIR_FIT_TX);
		CHECK(hrc7000_air_open(A, &prof, fit, on_event, NULL));
		air_tx_chunk_t c[] = { chunk(0, 144, 0), chunk(1, 144, 0), chunk(2, 144, 0), chunk(3, 51, AIR_TX_LAST) };
		for (int j = 0; j < 4; j++) CHECK(hrc7000_air_tx_queue(A, &c[j]));
		CHECK(hrc7000_air_tx_begin(A) && !rf_state && REG(C7_FM_PTT) == 1);
		CHECK((REG(C7_AUDIO_CONTROL) & 1u) && REG(C7_SYS_INTERP_MASK) == (1u << 15));
		pcm_request(2, true);
		CHECK(!rf_state);
		// Render a contiguous stream. Decimate only after filtering to catch errors at either boundary.
		air_softmodem_tx_t ref;
		CHECK(air_softmodem_tx_filter_open(&ref, &prof, pcm_path(&prof)));
		int16_t wave[12000];
		unsigned n = 0, played = 0;
		for (unsigned j = 0; n < 3u * HALF; j++)
			n += air_softmodem_tx_sym(&ref, air_sym_get(&prof.idle, j & 3u), wave + n);
		for (int j = 0; j < 4; j++)
			for (unsigned k = 0; k < c[j].nsyms; k++)
				n += air_softmodem_tx_sym(&ref, air_sym_get(c[j].syms, k), wave + n);
		unsigned needed = n;
		while (n < 11990) n += air_softmodem_tx_sym(&ref, AIR_SOFTMODEM_TX_NONE, wave + n);
		for (unsigned slot = 0; slot < 14 && hrc7000_air_tx_active(A); slot++) {
			pcm_request(1 + (slot & 1u), true);
			if (!hrc7000_air_tx_active(A)) break;
			CHECK(rf_state && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS);
			uint8_t *p = buf + C7_TX_RAM + 0x30u + (slot & 1u) * 2u * HALF;
			for (unsigned k = 0; k < HALF; k++, played += 3)
				CHECK((int16_t)(p[2*k] << 8 | p[2*k+1]) == wave[played]);
		}
		CHECK(played > needed && count_ev(AIR_EV_TX_STARTED) == 1 && count_ev(AIR_EV_TX_DONE) == 1);
		CHECK(!A->st.stalls && !A->st.tx_underruns && !rf_state && rf_on == 1 && rf_off == 1);
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up() && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS && REG(C7_FM_PTT) == 0);

		// Continuous traffic across the microsecond clock rollover and the 8-bit chunk indices.
		// Supply more than 256 chunks even at 2400 symbols/s. Only a missing clock should stop TX.
		now = 0xFFFF0000u;
		CHECK(hrc7000_air_open(A, &prof, fit, on_event, NULL));
		air_tx_chunk_t payload = chunk(0, 144, 0);
		unsigned sent = 0;
		for (unsigned half = 0; half < 560; half++) {
			while (hrc7000_air_tx_space(A)) {
				if (!hrc7000_air_tx_queue(A, &payload)) {
					CHECK(false);
					break;
				}
				sent++;
			}
			if (!half) CHECK(hrc7000_air_tx_begin(A));
			pcm_request(1 + (half & 1u), true);
			CHECK(hrc7000_air_tx_active(A) && rf_state == (half != 0));
			if (!hrc7000_air_tx_active(A)) break;
		}
		CHECK(sent > 256 && !A->st.stalls && !A->st.tx_underruns && A->st.tx_slots == 559);
		CHECK(REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS);
		hrc7000_air_tx_end(A);
		for (unsigned half = 0; half < 16 && hrc7000_air_tx_active(A); half++)
			pcm_request(1 + (half & 1u), true);
		CHECK(!rf_state && !hrc7000_air_tx_active(A) && !A->st.stalls && !A->st.tx_underruns);
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up());
	}
	// Short header. A 32 ms fill consumes more than 144 symbols at 4800 baud. A refill event
	// during the lead must let the framer top up before the first half with payload.
	setup();
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
	air_tx_chunk_t header = chunk(0, 144, 0), next = chunk(1, 144, AIR_TX_LAST);
	CHECK(hrc7000_air_tx_queue(A, &header) && hrc7000_air_tx_begin(A));
	pcm_request(1, true);
	pcm_request(2, true);
	CHECK(count_ev(AIR_EV_TX_SPACE) == 1 && count_ev(AIR_EV_TX_STARTED) == 0);
	CHECK(hrc7000_air_tx_queue(A, &next));
	for (unsigned i = 0; i < 8 && hrc7000_air_tx_active(A); i++) pcm_request(1 + (i & 1u), true);
	CHECK(!A->st.tx_underruns && !rf_state && count_ev(AIR_EV_TX_DONE) == 1);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());
	// A clock that never runs, halves out of turn, an abort, a mode change: the PA goes off, the chip's set-up comes back
	for (int error = 0; error < 7; error++) {
		setup();
		CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
		air_tx_chunk_t c = chunk(0, 144, 0);
		CHECK(hrc7000_air_tx_queue(A, &c) && hrc7000_air_tx_begin(A));
		if (error != 1) pcm_request(2, true);
		if (error == 0) { pcm_request(0, true); CHECK(!rf_state); }
		if (error == 2) { pcm_request(1, true); pcm_request(1, true); }
		if (error == 3) { pcm_request(1, true); hrc7000_air_tx_abort(A); }
		if (error == 4) { pcm_request(1, true); hrc7000_air_suspend(A); hrc7000_air_resume(A); }
		if (error == 5) { pcm_request(2, true); CHECK(!rf_state); }
		if (error == 6) { pcm_request(1, true); now += 127000; hrc7000_air_poll(A); CHECK(rf_state); now += 2000; }
		if (error == 0 || error == 1 || error == 5) now += 161000;
		hrc7000_air_poll(A);
		CHECK(!rf_state && !hrc7000_air_tx_active(A) && !REG(C7_FM_PTT));
		CHECK(A->st.stalls == (error != 3 && error != 4) && rf_on == (error == 2 || error == 3 || error == 4 || error == 6));
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up() && REG(C7_RF_MOD_BIAS) == DMR_MOD_BIAS);
	}
}

// The modem task late by one half, then by two with an interrupt lost: silence goes out where nothing was filled, the
// call goes on from the next symbol, and it ends as any other
static void test_pcm_late(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
	air_tx_chunk_t c[] = { chunk(0, 144, 0), chunk(1, 144, 0), chunk(2, 144, 0), chunk(3, 144, AIR_TX_LAST) };
	for (int j = 0; j < 4; j++) CHECK(hrc7000_air_tx_queue(A, &c[j]));
	CHECK(hrc7000_air_tx_begin(A));
	pcm_request(2, true);
	pcm_request(1, true);
	pcm_request(2, true);
	pcm_request(1, false);			// not filled ...
	uint8_t *half0 = buf + C7_TX_RAM + 0x30u;
	bool silent = true;
	for (unsigned k = 0; k < 2u * HALF; k++) silent = silent && half0[k] == 0;
	CHECK(silent && A->st.tx_underruns == 0);
	pcm_request(2, true);			// ... and now it plays
	CHECK(A->st.tx_underruns == 1 && count_ev(AIR_EV_TX_UNDERRUN) == 1 && rf_state && hrc7000_air_tx_active(A));
	now += 32000;				// an interrupt lost: the same half free again, two halves later
	pcm_request(2, true);
	CHECK(rf_state && hrc7000_air_tx_active(A) && A->st.stalls == 0);
	unsigned halves = 0;
	for (; halves < 16 && hrc7000_air_tx_active(A); halves++) pcm_request(1 + (halves & 1u), true);
	CHECK(halves < 16 && !rf_state && count_ev(AIR_EV_TX_DONE) == 1 && A->st.stalls == 0 && rf_on == 1 && rf_off == 1);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());

	// One interrupt served late, up to a whole half: the call goes on, timed from when that one was due
	for (unsigned late = 10000; late < 32000; late += 7000) {
		setup();
		CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
		for (int j = 0; j < 4; j++) CHECK(hrc7000_air_tx_queue(A, &c[j]));
		CHECK(hrc7000_air_tx_begin(A));
		for (unsigned i = 0; i < 5; i++) pcm_request(1 + (i & 1u), true);
		now += late;
		pcm_request(2, true);
		now -= late;
		CHECK(rf_state && hrc7000_air_tx_active(A) && A->st.stalls == 0);
		halves = 0;
		for (; halves < 16 && hrc7000_air_tx_active(A); halves++) pcm_request(1 + (halves & 1u), true);
		CHECK(halves < 16 && count_ev(AIR_EV_TX_DONE) == 1 && A->st.stalls == 0 && A->st.tx_underruns == 0);
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up());
	}

	// Another task ends the transmission while the modem task is filling a half: the receive copy leaves the memory
	// alone until it is out, and the receiver starts over after it
	setup();
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof) | AIR_FIT_RX, on_event, NULL));
	CHECK(hrc7000_air_tx_queue(A, &c[0]) && hrc7000_air_tx_begin(A));
	pcm_request(2, true);
	pcm_request(1, true);
	hrc7000_air_tx_abort(A);
	CHECK(A->copy && !A->pcm_on);
	A->pcm_busy = true;
	uint32_t head = A->head;
	now += 32000;
	REG(C7_FM_ADDR_SW) = 1u << 2;
	REG(C7_SYS_INTERP_LIST) = C7_SYS_FM_RX;
	hrc7000_air_isr_sys(A);
	REG(C7_SYS_INTERP_LIST) = 0;
	CHECK(A->head == head && A->st.overruns == 1 && A->gap);
	A->pcm_busy = false;
	hrc7000_air_close(A, true);

	// No path from the board for this profile or channel: the physical layer sends it
	setup();
	A->tx_path = NULL;
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof), on_event, NULL));
	CHECK(hrc7000_air_tx_queue(A, &c[0]) && hrc7000_air_tx_begin(A));
	CHECK(REG(C7_WORK_MODE) == C7_WORK_MODE_PHY && !A->pcm_on);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());
}

static void pcm_key(void)
{
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	for (int j = 0; j < 4; j++) CHECK(hrc7000_air_tx_queue(A, &c0));
	CHECK(hrc7000_air_tx_begin(A));
	for (unsigned i = 0; i < 4; i++) pcm_request(1 + (i & 1u), true);
}

static bool pcm_over(void)
{
	air_tx_chunk_t c0 = chunk(1, 144, 0), c1 = chunk(2, 144, AIR_TX_LAST);
	if (!hrc7000_air_tx_queue(A, &c0) || !hrc7000_air_tx_queue(A, &c1) || !hrc7000_air_tx_begin(A)) return false;
	for (unsigned i = 0; i < 16 && hrc7000_air_tx_active(A); i++) pcm_request(1 + (i & 1u), true);
	return !hrc7000_air_tx_active(A);
}

static void test_pcm_end_once(void)
{
	setup();
	CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof) | AIR_FIT_RX, on_event, NULL));
	end_once(pcm_key, 129000, pcm_over);
	hrc7000_air_close(A, true);
	CHECK(dmr_set_up());
}

// One buffer interrupt, due at `due`, served `late` us after it
static void pcm_served(uint32_t due, uint32_t late, unsigned sw)
{
	now = due - 32000 + late;
	pcm_request(sw, true);
}

// Interrupts served late one after the other. Each is timed from when it was due: what the last one was late takes
// nothing from the next. The call goes on, and one that really stops still ends
static void test_pcm_late_runs(void)
{
	static const uint16_t late[][6] = {
		{ 15000, 30000, 0, 0, 0, 0 }, { 30000, 0, 30000, 0, 31000, 0 }, { 31900, 31900, 31900, 0, 0, 0 },
		{ 0, 20000, 10000, 5000, 30000, 0 }, { 17000, 0, 0, 17000, 0, 0 },
	};
	air_tx_chunk_t c0 = chunk(0, 144, 0);
	uint32_t rnd = 2134;
	for (unsigned run = 0; run < 5 + 40; run++) {
		setup();
		CHECK(hrc7000_air_open(A, &prof, hrc7000_air_tx_fit(&prof) | AIR_FIT_RX, on_event, NULL));
		pcm_key();
		uint32_t due = now;
		unsigned n = 0, count = run < 5 ? 6 : 400;
		for (; n < count && hrc7000_air_tx_active(A); n++) {
			while (hrc7000_air_tx_space(A)) CHECK(hrc7000_air_tx_queue(A, &c0));
			rnd = rnd * 1103515245u + 12345u;
			uint32_t us = run < 5 ? late[run][n] : (rnd >> 16) % 32000u;
			// The buffer's clock against the timer's: up to 100 ppm either way
			due += run < 5 ? 32000u : run % 3 == 0 ? 31997u : run % 3 == 1 ? 32003u : 32000u;
			pcm_served(due, us, 1 + (n & 1u));
		}
		CHECK(n == count && rf_state && A->st.stalls == 0 && count_ev(AIR_EV_TX_DONE) == 0);
		// The buffer stops on one half: its interrupt again and again is no new half
		if (hrc7000_air_tx_active(A)) {
			unsigned stuck = 1;
			for (; stuck < 5 && rf_state; stuck++) pcm_served(due + 32000u * stuck, 0, 1 + ((count - 1u) & 1u));
			CHECK(!rf_state && A->st.stalls == 1);
		}
		CHECK(copy_set_up() && pcm_over() && count_ev(AIR_EV_TX_DONE) == 2 && copy_set_up());
		hrc7000_air_close(A, true);
		CHECK(dmr_set_up());
	}
}
#endif

int main(void)
{
#if HRC7000_AIR_PCM
	test_pcm();
	test_pcm_late();
	test_pcm_late_runs();
	test_pcm_end_once();
	printf("hrc7000AirPcmTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
#endif
	test_pure();
	test_tap();
	test_rx_session();
	test_tx();
	test_underrun_and_end();
	test_abort_watchdog_suspend();
	test_handoff_order();
	test_handoff_delay();
	test_handoff_lost_completion();
	test_handoff_cancel();
	test_handoff_restart();
	test_refused_start();
	test_delayed_refusal();
	test_abort_preempted();
	test_end_once();
	test_copy_watchdog();
	test_open_close_dmr();
	test_fuzz();
	printf("hrc7000AirTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
