// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The HR_C7000 RF task, glue and air provider as one platform model, for the tests that drive them with the production
// radio core (hrc7000CoreTest.c, through hrc7000CoreBridge.c). The production RF task (platform/hrc7000/dmr_rfburst.c),
// glue (dmr_glue.c) and provider (drivers/modem/hrc7000/hrc7000_air.c) are compiled as they are. The test supplies the
// scheduler (the RF task runs when stepped, at once inside every notification, or never), the timer, a fake RF chip pin
// and the board model below. See docs/spec/modem-hrc7000.md 10.5.
//
//   -DVARIANT_HANDOFF                the handoff hooks (rx_wait, rx_hold, rf_release, rx_resume)
//   -DHAVE_RX_PROFILE                the board's hrc_dmr_board_t has rx_profile
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "config.h"
#include "platform.h"
#include "hal_time.h"
#include "FreeRTOS.h"
#include "task.h"
#include "modem/hrc7000/hrc7000_air.h"
#include "audio_pcm.h"

#define Q(x) #x
#define QQ(x) Q(x)

// --- the target's primitives, as a host test has them ---
static uint32_t clock_us;
static bool in_isr, rf_running;
static unsigned suspended;
static int irq_masked;
static uint32_t irq_save(void) { return 0; }
static void irq_restore(uint32_t s) { (void)s; }
#define hrc_irq_save irq_save
#define hrc_irq_restore irq_restore
#define hrc_in_isr() in_isr
#define hrc_barrier() __atomic_thread_fence(__ATOMIC_SEQ_CST)
#define hrc_timer_ack(n) ((void)(n))
uint32_t hrc_micros(void) { return clock_us; }
#ifndef PLAT_BRIDGE
uint32_t hal_millis(void) { return clock_us / 1000u; }
#endif
void hal_delay_us(uint32_t us) { clock_us += us; }
uint32_t hrc_modem_irqs_mask(void) { irq_masked++; return 0; }
void hrc_modem_irqs_restore(uint32_t s) { (void)s; irq_masked--; }
static void (*irq_fn[64])(void);
void hrc_irq_register(uint8_t n, hrc_irq_fn fn) { irq_fn[n] = fn; }
void hrc_irq_enable(uint8_t n, bool on) { (void)n; (void)on; }
static bool timer_armed;
static uint32_t timer_us;
void hrc_timer_oneshot(uint8_t n, uint32_t us) { (void)n; timer_armed = true; timer_us = us; }
void hrc_timer_stop(uint8_t n) { (void)n; timer_armed = false; }
void hrc_audio_pcm_tx_gate(void) {}
void hrc_audio_pcm_gate_reset(void) {}
void hrc_audio_pcm_gate_stats(uint32_t *a, uint32_t *b, uint32_t *c) { *a = *b = *c = 0; }
void hrc_audio_pcm_stats(uint32_t *a, uint32_t *b, uint32_t *c) { *a = *b = *c = 0; }
bool hrc7000_dmr_short_lc(hrc7000_dmr_t *e, dmr_event_t *ev) { (void)e; (void)ev; return false; }

static void instant_checks(void);
// --- the scheduler: the RF task steps when the test says, at once inside a notification, or never (wedged) ---
static jmp_buf idle;
static void (*rf_fn)(void *);
static void (*dmr_fn)(void *);
static TaskHandle_t rf_handle;
static uint32_t mailbox;
static bool immediate, wedged;
static void (*wait_hook)(void);	// run once at the next timed wait of the RF task: another task acting in the gap
static void step(void)
{
	if (wedged || rf_running || suspended != 0 || rf_fn == NULL) {
		return;
	}
	rf_running = true;
	if (setjmp(idle) == 0) {
		rf_fn(NULL);
	}
	rf_running = false;
}
int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int priority, TaskHandle_t *out)
{
	(void)stack; (void)arg; (void)priority;
	if (strcmp(name, "dmrrf") == 0) {
		rf_fn = fn;
		*out = rf_handle = (TaskHandle_t)(uintptr_t)fn;
	} else {
		dmr_fn = fn;
		*out = (TaskHandle_t)(uintptr_t)fn;
	}
	return pdTRUE;
}
void xTaskNotify(TaskHandle_t t, uint32_t value, int action)
{
	(void)action;
	if (t == rf_handle) {
		mailbox |= value;
		if (immediate) {
			step();		// the higher priority task preempts the caller
		}
	}
}
void xTaskNotifyFromISR(TaskHandle_t t, uint32_t value, int action, BaseType_t *woken)
{
	(void)action; (void)woken;
	if (t == rf_handle) {
		mailbox |= value;
	}
}
void xTaskNotifyGive(TaskHandle_t t) { (void)t; }
void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *woken) { (void)t; (void)woken; }
int xTaskNotifyWait(uint32_t clear_in, uint32_t clear_out, uint32_t *value, TickType_t limit)
{
	(void)clear_in; (void)clear_out;
	instant_checks();	// every point where the RF task gives way is a point where another context observes
	if (limit != portMAX_DELAY && wait_hook != NULL) {
		void (*h)(void) = wait_hook;
		wait_hook = NULL;
		h();
	}
	if (mailbox == 0 && limit != portMAX_DELAY && timer_armed) {
		clock_us += timer_us;		// the board timer expires
		timer_armed = false;
		in_isr = true;
		irq_fn[IRQ_TIMER5]();
		in_isr = false;
	}
	if (mailbox != 0) {
		*value = mailbox;
		mailbox = 0;
		return pdTRUE;
	}
	if (limit == portMAX_DELAY) {
		longjmp(idle, 1);		// nothing to do: the task sleeps
	}
	return pdFALSE;
}
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks) { (void)clear; (void)ticks; return 0; }
void *pvPortMalloc(size_t n) { return malloc(n); }
void vPortFree(void *p) { free(p); }
void vTaskDelay(TickType_t ticks) { clock_us += 1000u * ticks; step(); }	// the RF task outranks the caller
void vTaskSuspendAll(void) { suspended++; }
BaseType_t xTaskResumeAll(void)
{
	if (--suspended == 0 && immediate) {
		step();
	}
	return pdFALSE;
}

// --- the production code under test ---
#include "dmr_glue.h"
#include "dmr_rfburst.h"
#include "../../platform/hrc7000/dmr_rfburst.c"
#include "../../platform/hrc7000/dmr_glue.c"

// --- the test's chip, and the board model ---
#define REG(off)	regs[(off) / 4]
static uint32_t regs[0x600 / 4];
static uint8_t buf[0xA00];
static hrc7000_t dev;

#define W_P25	0x3028u		// BOARD_FD6818_B_C4FM_BW
#define W_DMR	0x3048u		// the set-up B DMR word

static bool mode_away;		// the board is in another mode (FM)
static bool tx_pin;		// the RF chip's TX state: set by the board's TX on (in its first step), cleared by its TX off
static bool pa_cut;		// the board's own PA cut (tx_end), independent of the RF task
static bool b_tx;		// the board's `transmitting` (tx_start .. tx_end)
static bool b_have_rx;		// the board's receive channel (cleared by a mode change)
static bool c4fm;		// the board's c4fm_rx: the profile of the open session
static uint16_t reg43;		// FD6818 0x43
static bool sess_p25;		// truth: a P25 Phase 1 session is open
static int on_calls, off_calls, bad_write_keyed;

static uint16_t want_d(void) { return c4fm ? W_P25 : W_DMR; }
static uint32_t v2_t0, v2_max_us, v2_max_wedged_us;
static bool v2_open;
static bool cur_wedge_flag;
static void f_write(uint16_t w)
{
	if (v2_open && w == want_d()) {
		uint32_t d = clock_us - v2_t0;
		if (cur_wedge_flag) { if (d > v2_max_wedged_us) v2_max_wedged_us = d; }
		else if (d > v2_max_us) v2_max_us = d;
		v2_open = false;
	}
	if (tx_pin) {
		bad_write_keyed++;	// a filter write while the RF is keyed
	}
	reg43 = w;
}
// dig_bw_sync of the proposed board change; for a tree without it the same call is the board's retune
static void f_sync(void)
{
	if (b_have_rx && reg43 != want_d()) {
		f_write(want_d());
	}
}

static void pin_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)at;
	on_calls++;
	tx_pin = true;		// the RF chip goes to TX first ...
	pa_cut = false;
	wait(500);		// ... and the PA points follow: the key-up is in flight here
}
static void pin_off(hrc_rfburst_wait_fn wait)
{
	off_calls++;
	wait(800);		// the board's fall: a sleep on the timer, where the radio task runs
	tx_pin = false;		// the RF chip back in receive ...
#ifdef NARROW_BURST_OFF
	f_sync();		// ... and the P25 word with it, in the RF task (the proposed burst_off)
#endif
}
static const hrc_rfburst_board_t bursthooks = { .on = pin_on, .off = pin_off };

#ifdef HAVE_RX_PROFILE
static void board_profile(const air_profile_t *p)
{
	bool wide = p != NULL && p->shape == AIR_SHAPE_C4FM && p->sym_rate == 4800;
	if (wide != c4fm) {
		c4fm = wide;
		if (!b_tx) {
#ifdef RESUME_ANY
			if (!mode_away) {
				f_write(want_d());	// B: written at open and close in DMR mode, with or without a receive channel
			}
#else
			f_sync();	// #1825: written at open and close when there is a receive channel and no transmission
#endif
		}
	}
}
#endif
#ifdef VARIANT_HANDOFF
static bool board_wanted(void) { return c4fm; }
static int restore_calls, restore_bad;
static void board_restore(void)
{
	restore_calls++;
	restore_bad += tx_pin || rf_tx || AIR->copy;	// the RF off, the copy not yet started
#ifndef RESUME_ANY
	if (b_have_rx)
#endif
	{
		f_write(want_d());	// RESUME_ANY: not tied to the receive channel (B's rx_resume)
	}
}
#endif
static const hrc_dmr_board_t board_b = { .burst = &bursthooks, .air_verified = true,
#ifdef HAVE_RX_PROFILE
	.rx_profile = board_profile,
#endif
#ifdef VARIANT_HANDOFF
	.rx_resume_wanted = board_wanted, .rx_resume = board_restore,
#endif
};

// tx_start in DMR mode: the DMR word over whatever is there (the transmit chain is unchanged by every candidate)
static void board_tx_entry(void)
{
	b_tx = true;
	reg43 = W_DMR;
	hrc_rfburst_arm();	// tx_start in DMR mode arms the burst task (dmr_keyed, hrc_rfburst_arm)
}
// The core's TX off (radio_sm.c hw_tx_off, after TX_DONE or at its time-out): the board's tx_end disarms the burst task
// (it waits for the RF task up to 40 ms), cuts the PA itself, and retunes: the chip is put back in receive and the digital
// filter is the board's own retune (the retune's `back` path included)
static void core_tx_off(void)
{
	bool save = immediate;
	immediate = true;	// the RF task outranks the caller: the abort runs at once unless the task is wedged
	hrc_rfburst_disarm();
	immediate = save;
	pa_cut = true;
	b_tx = false;
	if (tx_pin) {
		tx_pin = false;		// retune: fd6818_set_state(RX) when the chip is not receiving at the channel already
	}
	if (b_have_rx) {
		f_sync();
	}
}
static void board_retune(void)	// the core's rx() after a mode change: tunes, writes the digital word
{
	if (b_tx) {
		return;
	}
	b_have_rx = true;
	f_write(want_d());
}

// --- the provider's soft modem, as the other air tests have it ---
bool air_softmodem_rx_open(air_softmodem_t *m, const air_profile_t *p, uint32_t rate_hz, uint16_t a, uint16_t b,
			   air_softmodem_out_t out, void *ctx)
{
	(void)m; (void)p; (void)a; (void)b; (void)out; (void)ctx;
	return rate_hz == HRC7000_AIR_RATE_HZ;
}
bool air_softmodem_rx_path(air_softmodem_t *m, const hal_baseband_t *bb) { (void)m; (void)bb; return true; }
void air_softmodem_rx_reset(air_softmodem_t *m) { (void)m; }
void air_softmodem_rx(air_softmodem_t *m, const int16_t *s, uint16_t n, uint32_t t) { (void)m; (void)s; (void)n; (void)t; }
uint32_t air_softmodem_rx_fit(const air_profile_t *p, const hal_baseband_t *bb) { (void)p; (void)bb; return AIR_FIT_RX; }

static int done_evs;
static void on_event(const air_event_t *ev, void *ctx)
{
	(void)ctx;
	if (ev->kind == AIR_EV_TX_DONE) {
		done_evs++;
	}
}

static air_profile_t p25, nxdn;
static void profiles(void)
{
	memset(&p25, 0, sizeof p25);
	p25.sym_rate = 4800;
	p25.levels = 4;
	p25.idle = 0x77;
	p25.shape = AIR_SHAPE_C4FM;
	p25.dev_outer_hz = 1800;
	p25.timing = AIR_TIMING_CONTINUOUS;
	p25.nsyncs = 1;
	p25.sync[0].nsyms = 24;
	nxdn = p25;
	nxdn.shape = AIR_SHAPE_RRC;
	nxdn.shape_param = 20;
}
static air_tx_chunk_t chunk(int k)
{
	air_tx_chunk_t c;
	memset(&c, 0, sizeof c);
	c.nsyms = 144;
	for (int i = 0; i < HRC7000_AIR_HALF_BYTES; i++) {
		c.syms[i] = (uint8_t)(k * 37 + i * 5 + 1);
	}
	return c;
}

static bool entered;
#define SESS (air_on && AIR->open)
#define TAP (air_on && AIR->tap)
static bool tap_on;
static int sess;			// 0 none, 1 P25, 2 NXDN
static void fresh(void)
{
	if (TAP) {
		hrc_tap_stop();
	}
	if (SESS) {
		hrc_air.close();
	}
	memset(regs, 0, sizeof regs);
	memset(buf, 0, sizeof buf);
	clock_us = 1000000;
	mailbox = 0;
	immediate = wedged = in_isr = false;
	suspended = 0;
	wait_hook = NULL;
	timer_armed = false;
	rf_tx = rf_busy = cont = false;
#ifdef VARIANT_HANDOFF
	rel_token = 0;
	rel_busy = false;
#endif
	pending = 0;
#ifdef VARIANT_HANDOFF
	req_seq = on_seq = off_seq = 0;
#endif
	tx_pin = pa_cut = b_tx = c4fm = sess_p25 = false;
	b_have_rx = true;
	reg43 = W_DMR;
	on_calls = off_calls = bad_write_keyed = 0;
#ifdef VARIANT_HANDOFF
	restore_calls = restore_bad = 0;
#endif
	done_evs = 0;
	tap_on = mode_away = false;
	sess = 0;
	hrc7000_attach(&dev, regs, buf);
	REG(C7_WORK_MODE) = C7_WORK_MODE_DMR;
	REG(C7_SYS_INTERP_MASK) = 0x1234u;
	REG(C7_FM_BANDWIDTH) = 0x40u;
	REG(C7_FM_DEV_COEF) = 0x33500u;
	dev.tx_pre_on = dev.rf_tx_lead = 11;
	REG(C7_RF_CONTROL) = 0x000B0B1Au;
	if (!entered) {
		hrc_dmr_board_init(&dev, &board_b);
		hrc_dmr_enter();
		entered = true;
	}
	brd = &board_b;
	hrc_rfburst_init(&dev, &bursthooks);
	hrc_rfburst_arm();
}

static void isr(int n)
{
	in_isr = true;
	irq_fn[n]();
	in_isr = false;
	if (immediate && mailbox != 0) {
		step();		// the RF task preempts on the interrupt's exit
	}
}
static void slot(void) { clock_us += 30000; isr(IRQ_MODEM_TS_TX); }

// ---------------------------------------------------------------- the operations
enum {
	V_COPY_ON_KEYED,	// instant: the receive copy runs while the RF chip is still keyed
	V_COPY_BEFORE_FILTER,	// instant: the receive copy starts with the digital filter not the session's
	V_WRITE_KEYED,		// instant: a filter write while the RF is keyed
	V_HOLD_UNCONFIRMED,	// instant: pending() false while the chip is keyed or the RF task is in a sequence
	Q_RF_QUIET,		// drain: RF off, the RF task idle, nothing pending
	Q_COPY,			// drain: the copy runs exactly when a session or tap is open and the chip is in DMR
	Q_FILTER,		// drain: the filter is the session's after the core retuned
	Q_NO_STUCK_WAIT,	// drain: no wait remains
	Q_LIVE_KEYUP,		// drain: a new key-up is accepted by an open session
	Q_SESSION_STATE,	// drain: the board's profile follows the session
	V_KEY_LOST,		// instant: a key-up the provider accepted (RF task running) never keyed the chip
	V_READY_RF_UNCONFIRMED,	// instant: tx_ready true while the RF is keyed, the RF task is in a sequence or a release is open
	V_BEGIN_PENDING,	// instant: the provider accepts a start while the RF task has not confirmed an earlier RF-off
	NV
};
static void note(int v);
static int press_refused, press_ok;
static void core_tx_off(void);
static void board_retune(void);
static void op_open(const air_profile_t *p, int which)
{
	if (air_on) {
		return;
	}
	bool was_away = mode_away;
	if (was_away) {
		return;	// the board is in another mode: no session opens there
	}
	// The core's contract (radio_sm.c air_stop, set_mode, hw_rx, air_begin): a session opens on a tuned receiver after the
	// board's TX off, never over a board that is still transmitting
	if (b_tx) {
		core_tx_off();
	}
	if (!b_have_rx) {
		board_retune();
	}
	if (hrc_air.open(p, on_event, NULL)) {
		sess = which;
		sess_p25 = which == 1;
	}
}
static void op_open_p25(void) { op_open(&p25, 1); }
static void op_open_nxdn(void) { op_open(&nxdn, 2); }
static void op_close(void)
{
	if (SESS) {
		hrc_air.close();
		sess = 0;
		sess_p25 = false;
	}
}
// gated: the core's door (air_key_go, key_tx): the board's entry and the start only when the provider says it is ready
static void begin_tx_ex(bool serve, bool gated)
{
	if (!SESS || mode_away) {
		return;
	}
	air_tx_chunk_t c = chunk(1);
	if (gated && !hrc_air.tx_ready()) {
		press_refused++;
		return;
	}
	board_tx_entry();			// the core's hw_tx runs the board's transmit entry before the provider's tx_begin
	bool pend = hrc_rfburst_pending();
	bool started = hrc_air.tx_queue(&c) && hrc_air.tx_queue(&c) && hrc_air.tx_begin();
	if (started && pend) {
		note(V_BEGIN_PENDING);
	}
	if (!started) {
		press_refused++;
		return;
	}
	press_ok++;
	isr(IRQ_MODEM_RF_TX);
	slot();
	if (serve) {
		step();
		if (!wedged && !tx_pin && AIR->tx != HRC7000_AIR_RX) {
			note(V_KEY_LOST);
		}
	}
}
static void begin_tx(bool serve) { begin_tx_ex(serve, true); }
static void op_key(void) { begin_tx(true); }
static void op_keyq(void) { begin_tx(false); }
static void op_key_raw(void) { begin_tx_ex(true, false); }	// a caller that does not ask: only the provider's start guards
static void op_end_last(void)
{
	if (SESS) {
		hrc_air.tx_end();
		for (int i = 0; i < 10 && hrc7000_air_tx_active(AIR); i++) {
			slot();
		}
	}
}
static void op_abort(void) { if (SESS) hrc_air.tx_abort(); }
static void op_stall(void) { if (SESS) { clock_us += 201000; hrc7000_air_poll(AIR); } }
static void op_poll_late(void) { clock_us += 150000; if (air_on || tap_on) hrc7000_air_poll(AIR); }
static void op_suspend(void)
{
	if (mode_away) {
		return;
	}
	hrc_dmr_leave();
	REG(C7_WORK_MODE) = 0x55;	// the board's own mode set-up (FM)
	mode_away = true;
	b_have_rx = false;		// a mode change drops the receive channel
}
static void op_resume(void)
{
	if (!mode_away) {
		return;
	}
	mode_away = false;
	hrc_dmr_enter();		// the digital entry; the core tunes next (op_retune)
}
static void op_retune(void) { if (!mode_away) board_retune(); }
static void op_tap_start_raw(void)
{
	if (!air_on && !mode_away && hrc_tap_start()) {
		tap_on = true;
	}
}
static void op_tap_start(void)
{
	if (b_tx && !air_on) {
		core_tx_off();		// the core ends the board's transmission, then tunes, before the tap starts
	}
	if (!b_have_rx && !mode_away) {
		board_retune();
	}
	if (!air_on && !mode_away && hrc_tap_start()) {
		tap_on = true;
	}
}
static void op_tap_stop(void) { if (TAP) { hrc_tap_stop(); } tap_on = false; }
static void op_step(void) { step(); }
static void op_core_tx_off(void) { core_tx_off(); }

typedef struct {
	const char *name;
	void (*fn[4])(void);	// the steps, in order
	bool inject;		// performed by another task inside the RF task's next timed wait (a key-up or key-down in flight)
	bool preempt;		// the RF task preempts at every notification of this operation
} op_t;
static void ready_check(void)
{
	if (hrc_air.tx_ready != NULL && hrc_air.tx_ready() && (tx_pin || rf_tx || rf_busy || hrc_rfburst_pending() ||
	    (air_on && AIR->copy_wait))) {
		note(V_READY_RF_UNCONFIRMED);
	}
}
static op_t optab[96];
static int nops;
static void add(const char *n, bool inj, bool pre, void (*a)(void), void (*b)(void), void (*c)(void), void (*d)(void))
{
	op_t *o = &optab[nops++];
	o->name = n;
	o->inject = inj;
	o->preempt = pre;
	o->fn[0] = a; o->fn[1] = b; o->fn[2] = c; o->fn[3] = d;
}
static const op_t *inject_op;
static void do_inject(void)
{
	const op_t *o = inject_op;
	inject_op = NULL;
	if (o == NULL) {
		return;
	}
	for (int i = 0; i < 4 && o->fn[i] != NULL; i++) {
#ifdef VARIANT_HANDOFF
		// what every other context sees while the RF task is inside a sequence: a key-up in flight or a key-down running
		if ((tx_pin || rf_busy) && !hrc_rfburst_pending()) {
			note(V_HOLD_UNCONFIRMED);
		}
#endif
		o->fn[i]();
		ready_check();
		instant_checks();
	}
}
static void build_ops(void)
{
	nops = 0;
	add("nop", false, false, NULL, NULL, NULL, NULL);
	add("open_p25", false, false, op_open_p25, NULL, NULL, NULL);
	add("open_nxdn", false, false, op_open_nxdn, NULL, NULL, NULL);
	add("close", false, false, op_close, NULL, NULL, NULL);
	add("key", false, false, op_key, NULL, NULL, NULL);
	add("key_queued", false, false, op_keyq, NULL, NULL, NULL);
	add("key_raw", false, false, op_key_raw, NULL, NULL, NULL);
	add("end_last", false, false, op_end_last, NULL, NULL, NULL);
	add("abort", false, false, op_abort, NULL, NULL, NULL);
	add("stall", false, false, op_stall, NULL, NULL, NULL);
	add("suspend", false, false, op_suspend, NULL, NULL, NULL);
	add("resume", false, false, op_resume, NULL, NULL, NULL);
	add("retune", false, false, op_retune, NULL, NULL, NULL);
	add("tap_start", false, false, op_tap_start, NULL, NULL, NULL);
	add("tap_stop", false, false, op_tap_stop, NULL, NULL, NULL);
	add("rf_step", false, false, op_step, NULL, NULL, NULL);
	add("core_tx_off", false, false, op_core_tx_off, NULL, NULL, NULL);
	add("poll_late", false, false, op_poll_late, NULL, NULL, NULL);
	/* the core's own order (radio_sm.c air_stop, set_mode, hw_rx, air_begin): close, the board's TX off, the tune, the open */
	add("core_reopen_p25", false, false, op_close, op_core_tx_off, op_retune, op_open_p25);
	add("core_reopen_nxdn", false, false, op_close, op_core_tx_off, op_retune, op_open_nxdn);
	/* with the RF task preempting at every notification of the operation */
	add("open_p25!", false, true, op_open_p25, NULL, NULL, NULL);
	add("close!", false, true, op_close, NULL, NULL, NULL);
	add("abort!", false, true, op_abort, NULL, NULL, NULL);
	add("resume!", false, true, op_resume, NULL, NULL, NULL);
	add("tap_start!", false, true, op_tap_start, NULL, NULL, NULL);
	add("tap_start_raw", false, false, op_tap_start_raw, NULL, NULL, NULL);
	add("tap_start_raw!", false, true, op_tap_start_raw, NULL, NULL, NULL);
	add("end_last!", false, true, op_end_last, NULL, NULL, NULL);
	/* performed inside the RF task's next timed wait: a key-up or a key-down in flight (the RF task then finishes) */
	add("in_wait:abort", true, false, op_abort, NULL, NULL, NULL);
	add("in_wait:close", true, false, op_close, NULL, NULL, NULL);
	add("in_wait:close+open_p25", true, false, op_close, op_open_p25, NULL, NULL);
	add("in_wait:abort+close+open_p25", true, false, op_abort, op_close, op_open_p25, NULL);
	add("in_wait:abort+suspend+resume", true, false, op_abort, op_suspend, op_resume, NULL);
	add("in_wait:suspend+resume", true, false, op_suspend, op_resume, NULL, NULL);
	add("in_wait:abort+close+tap_start", true, false, op_abort, op_close, op_tap_start, NULL);
	add("in_wait:abort+core_tx_off", true, false, op_abort, op_core_tx_off, NULL, NULL);
	add("in_wait:core_tx_off", true, false, op_core_tx_off, NULL, NULL, NULL);
	add("in_wait:end_last", true, false, op_end_last, NULL, NULL, NULL);
}
static void run_op(int k)
{
	const op_t *o = &optab[k];
	bool save = immediate;
	if (o->preempt) {
		immediate = true;
	}
	if (o->inject) {
		inject_op = o;
		wait_hook = do_inject;
		step();
		if (wait_hook != NULL) {	// the RF task had no timed wait to preempt: the operation runs after it
			wait_hook = NULL;
			do_inject();
		}
	} else {
		for (int i = 0; i < 4 && o->fn[i] != NULL; i++) {
			o->fn[i]();
			ready_check();
			instant_checks();
		}
	}
	immediate = save;
}

