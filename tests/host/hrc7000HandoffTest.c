// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The shutdown of an air transmission through the production code: platform/hrc7000/dmr_rfburst.c (the RF task body, its
// mailbox of events and its release) and dmr_glue.c (hrc_air, the interrupt entries, the locks) compiled as they are,
// over the real provider (hrc7000_air.c) and slot engine, on an array standing in for the modem registers. What is the
// test's: the scheduler (the RF task runs when the test steps it, at once inside a notification, or not at all),
// the timer, a fake RF chip pin and a fake board. See docs/spec/modem-hrc7000.md 10.5.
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
#include "air/air_session.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
	failures++; } } while (0)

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
uint32_t hal_millis(void) { return clock_us / 1000u; }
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
void vTaskDelay(TickType_t ticks) { clock_us += 1000u * ticks; }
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

// --- what the test's chip and board are ---
#define REG(off)	regs[(off) / 4]
static uint32_t regs[0x600 / 4];
static uint8_t buf[0xA00];
static hrc7000_t dev;

static bool tx_pin;		// the RF chip's TX state: set by the board's TX on, cleared only by its TX off
static bool pa_cut;		// the board's own PA cut (its tx_end), independent of the RF task
static int on_calls, off_calls, restore_calls, restore_bad;
static const void *noted;	// the board's receive profile as rx_profile left it
static void (*in_restore)(void);

static bool slow_on;
static void pin_on(hrc_rfburst_wait_fn at, hrc_rfburst_wait_fn wait)
{
	(void)at; (void)wait;
	on_calls++;
	tx_pin = true;
	pa_cut = false;
	if (slow_on) {
		wait(800);	// the key-up's own timed wait: another task acts while the RF is going to TX
	}
}
static void pin_off(hrc_rfburst_wait_fn wait)
{
	off_calls++;
	wait(800);		// the board's fall: a sleep on the timer, where the radio task runs
	tx_pin = false;
}
static const hrc_rfburst_board_t bursthooks = { .on = pin_on, .off = pin_off };

static void board_profile(const air_profile_t *p) { noted = p; }	// notes only: the RF can be transmitting here
static const void *written;	// the profile whose words the RF chip holds
// The receive words: with the RF off and before the copy, always
static void board_resume(void)
{
	restore_calls++;
	restore_bad += tx_pin || rf_tx || (air_on && AIR->copy);
	written = noted;
	if (in_restore != NULL) {
		in_restore();
	}
}
static const hrc_dmr_board_t board_wait = { .burst = &bursthooks, .air_verified = true, .rx_profile = board_profile,
	.rx_resume = board_resume };
// A board that switches its RF at once, without an RF task
static void plain_switch(bool tx)
{
	on_calls += tx;
	off_calls += !tx;
	tx_pin = tx;
}
static const hrc_dmr_board_t board_plain = { .rf_switch = plain_switch, .air_verified = true };

// The core's TX off (radio_sm.c hw_tx_off, after TX_DONE or at its time-out): the board's tx_end disarms the burst task
// and cuts the PA itself, whatever the RF task is doing
static void core_tx_off(void)
{
	hrc_rfburst_disarm();
	pa_cut = true;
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

static int nevs, done_evs, last_done_arg;
static void on_event(const air_event_t *ev, void *ctx)
{
	(void)ctx;
	nevs++;
	if (ev->kind == AIR_EV_TX_DONE) {
		done_evs++;
		last_done_arg = ev->arg;
	}
}
static void poll(void) { hrc7000_air_poll(AIR); }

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

static bool copy_started(void) { return AIR->copy; }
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
// A clean start: no session, no pending RF work, the board as given; the session is opened by the caller
static void fresh(const hrc_dmr_board_t *b)
{
	if (air_on) {
		hrc_air.close();
	}
	memset(regs, 0, sizeof regs);
	memset(buf, 0, sizeof buf);
	clock_us = 1000000;
	mailbox = 0;
	immediate = wedged = in_isr = false;
	suspended = 0;
	wait_hook = NULL;
	slow_on = false;
	timer_armed = false;
	rf_tx = rf_busy = cont = false;
	rel_token = 0;
	rel_busy = false;
	pending = 0;
	req_seq = on_seq = off_seq = 0;
	tx_pin = pa_cut = false;
	on_calls = off_calls = restore_calls = restore_bad = 0;
	nevs = done_evs = last_done_arg = 0;
	noted = written = NULL;
	in_restore = NULL;
	hrc7000_attach(&dev, regs, buf);
	REG(C7_WORK_MODE) = C7_WORK_MODE_DMR;
	REG(C7_SYS_INTERP_MASK) = 0x1234u;
	REG(C7_FM_BANDWIDTH) = 0x40u;
	REG(C7_FM_DEV_COEF) = 0x33500u;
	dev.tx_pre_on = dev.rf_tx_lead = 11;
	REG(C7_RF_CONTROL) = 0x000B0B1Au;
	if (!entered) {
		hrc_dmr_board_init(&dev, b);
		hrc_dmr_enter();
		entered = true;
	}
	brd = b;
	hrc_rfburst_init(&dev, &bursthooks);	// the task exists already after the first call
	hrc_rfburst_arm();
}

static bool open_session(const air_profile_t *p)
{
	return hrc_air.open(p, on_event, NULL);
}

// A session opened with the RF off has its words written and receives at once. The counts then start over
static void open_idle(const air_profile_t *p)
{
	CHECK(open_session(p) && air_on);
	CHECK(copy_started() && !AIR->copy_wait && restore_bad == 0);
	CHECK(brd->rx_resume == NULL || (restore_calls == 1 && written == p));
	restore_calls = 0;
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

// A keyed transmission: begun, the RF TX interrupt taken. serve: the RF task runs the key-up now (else it is queued)
static void key(bool serve)
{
	air_tx_chunk_t c = chunk(1);
	CHECK(hrc_air.tx_queue(&c) && hrc_air.tx_queue(&c) && hrc_air.tx_begin());
	isr(IRQ_MODEM_RF_TX);
	slot();
	if (serve) {
		step();
	}
}

enum { END_LAST, END_ABORT, END_STALL, END_NO_KEY, ENDS };
// A transmission that ends in one of the ways
static void tx_to(int how)
{
	bool serve = !immediate;
	if (how == END_NO_KEY) {
		air_tx_chunk_t c = chunk(2);
		CHECK(hrc_air.tx_queue(&c) && hrc_air.tx_begin());
		slot();
	} else {
		key(serve && how != END_LAST ? true : serve);
	}
	switch (how) {
	case END_LAST:
		hrc_air.tx_end();
		for (int i = 0; i < 10 && hrc7000_air_tx_active(AIR); i++) {
			slot();
		}
		break;
	case END_ABORT:
		hrc_air.tx_abort();
		break;
	default:
		clock_us += 201000;
		poll();
		break;
	}
}

static void test_exits_in_order(void)
{
	for (int how = 0; how < ENDS; how++) {
		for (int imm = 0; imm < 2; imm++) {
			fresh(&board_wait);
			open_idle(&p25);
			immediate = imm;
			tx_to(how);
			poll();
			bool keyed = how != END_NO_KEY;
			CHECK(done_evs == 1);			// TX_DONE does not wait for the RF task
			if (!imm) {
				CHECK(!copy_started() && restore_calls == 0 && AIR->copy_wait);	// RF-off requested, not run
				CHECK(tx_pin == keyed);
				step();
			}
			CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && copy_started() && !AIR->copy_wait);
			CHECK(off_calls == (keyed ? 1 : 0) && on_calls == (keyed ? 1 : 0));
			CHECK(!hrc_rfburst_pending());
			hrc_air.close();
		}
	}
}

// The core's time-out (and every TX off) must cut the PA by itself: TX_DONE comes with the RF task wedged, however long
static void test_wedged_rf_task(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	wedged = true;
	hrc_air.tx_abort();
	for (int i = 0; i < 10; i++) {
		hrc_air.tx_abort();		// the core's repeated aborts add nothing and cost nothing
	}
	clock_us += 101000;
	poll();
	CHECK(done_evs == 1 && tx_pin && !copy_started() && restore_calls == 0);
	core_tx_off();				// what hw_tx_off does on TX_DONE
	CHECK(pa_cut && tx_pin);		// the PA is cut though the RF task has not run
	clock_us += 500000;
	poll();
	CHECK(!copy_started() && restore_calls == 0 && AIR->st.rf_off_kicks >= 1);
	air_tx_chunk_t c = chunk(3);
	CHECK(hrc_air.tx_queue(&c) && !hrc_air.tx_begin());	// no new key-up on an unconfirmed RF-off
	wedged = false;
	step();					// the RF task runs again: the OFF, the filter, then the copy
	CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && copy_started());
	hrc_air.close();
}

// An abort before the RF task reached the key-up: no key-up, but the completion and the copy
static void test_abort_voids_queued_on(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	key(false);				// the RF TX interrupt's ON is queued
	hrc_air.tx_abort();
	step();
	CHECK(on_calls == 0 && off_calls == 0 && !tx_pin);
	CHECK(restore_calls == 1 && restore_bad == 0 && copy_started());
	// A later transmission keys normally
	poll();
	key(true);
	CHECK(on_calls == 1 && tx_pin);
	hrc_air.tx_abort();
	step();
	CHECK(!tx_pin && off_calls == 1 && copy_started());
	hrc_air.close();
}

static void suspend_resume(void)
{
	hrc_dmr_leave();
	REG(C7_WORK_MODE) = 0x55;	// the board's own mode set-up
	hrc_dmr_enter();
}
static void close_reopen(void)
{
	hrc_air.close();
	CHECK(open_session(&p25));
}

// The receive copy does not start on a keyed RF, whichever way the session restarts in the gap of the RF task's TX off
static void test_restart_in_the_off_wait(void)
{
	for (int via_wait = 0; via_wait < 2; via_wait++) {
		for (int how = 0; how < 2; how++) {
			fresh(&board_wait);
			open_idle(&p25);
			key(true);
			hrc_air.tx_abort();
			if (via_wait) {
				wait_hook = how == 0 ? suspend_resume : close_reopen;	// inside the board's fall
			} else {
				(how == 0 ? suspend_resume : close_reopen)();	// before the RF task ran at all
			}
			CHECK(!copy_started() || via_wait);
			if (!via_wait) {
				CHECK(tx_pin && restore_calls == 0 && AIR->copy_wait);
			}
			step();
			poll();
			CHECK(!tx_pin && restore_calls >= 1 && restore_bad == 0);
			CHECK(copy_started() && !AIR->copy_wait && !hrc_rfburst_pending());
			hrc_air.close();
		}
	}
}


// The RF-off belongs to the RF, not to a session: a close, a suspend or a tap that follows a transmission nobody
// aborted first still waits for it, and a restore the session lost with its token is written again
static void direct_end_checks(void)
{
	CHECK(!copy_started() && AIR->copy_wait && tx_pin && restore_calls == 0);
	step();
	poll();
	CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && copy_started() && !AIR->copy_wait &&
	      !hrc_rfburst_pending());
}

static void test_direct_exits(void)
{
	// Direct suspend with the transmission running, then resume
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_dmr_leave();
	REG(C7_WORK_MODE) = 0x55;
	hrc_dmr_enter();
	direct_end_checks();
	hrc_air.close();

	// Direct close with the transmission running, then a P25 session
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.close();
	CHECK(open_session(&p25));
	direct_end_checks();
	hrc_air.close();

	// The RF-off completes while the session is suspended: the token is gone, the filter still gets written at resume
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_dmr_leave();
	step();
	CHECK(!tx_pin && !hrc_rfburst_pending() && restore_calls == 0);
	hrc_dmr_enter();
	CHECK(restore_calls == 1 && restore_bad == 0 && copy_started() && !AIR->copy_wait);
	hrc_air.close();

	// A transmission aborted in another mode, then a P25 session before the RF task ran
	fresh(&board_wait);
	open_idle(&nxdn);
	key(true);
	hrc_air.tx_abort();
	hrc_air.close();
	CHECK(open_session(&p25));
	direct_end_checks();
	hrc_air.close();

	// The raw tap: not before the RF-off, and stopping it cancels the wait
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.tx_abort();
	hrc_air.close();
	CHECK(hrc_tap_start());
	CHECK(!copy_started() && AIR->copy_wait && tx_pin);
	step();
	CHECK(copy_started() && !AIR->copy_wait && restore_calls == 1 && restore_bad == 0 && written == NULL);
	hrc_tap_stop();
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.tx_abort();
	hrc_air.close();
	CHECK(hrc_tap_start());
	hrc_tap_stop();
	step();
	CHECK(!copy_started() && !AIR->copy_wait);
}

// Another task acts while the RF task is inside the key-up (the RF is going to TX and the task has not set rf_tx yet)
static bool copy_in_flight_bad;
static void abort_close_reopen_in_flight(void)
{
	hrc_air.close();		// the transmission is still running: a direct close, no release of its own
	CHECK(open_session(&p25));
	copy_in_flight_bad |= copy_started() || !hrc_rfburst_pending();
}
static void tap_in_flight(void)
{
	hrc_air.close();
	CHECK(hrc_tap_start());
	copy_in_flight_bad |= copy_started() || !hrc_rfburst_pending();
	hrc_tap_stop();
}

static void test_key_up_in_flight(void)
{
	// Close and reopen inside the key-up: the copy waits for the RF to be off, though rf_tx was not set yet
	fresh(&board_wait);
	slow_on = true;
	copy_in_flight_bad = false;
	open_idle(&p25);
	air_tx_chunk_t c = chunk(1);
	CHECK(hrc_air.tx_queue(&c) && hrc_air.tx_queue(&c) && hrc_air.tx_begin());
	isr(IRQ_MODEM_RF_TX);
	slot();
	wait_hook = abort_close_reopen_in_flight;
	step();
	CHECK(!copy_in_flight_bad);
	slow_on = false;
	step();
	poll();
	CHECK(!tx_pin && copy_started() && !AIR->copy_wait && !hrc_rfburst_pending() && restore_bad == 0);
	hrc_air.close();

	// The raw tap inside the key-up: the same wait, and its stop leaves nothing behind
	fresh(&board_wait);
	slow_on = true;
	copy_in_flight_bad = false;
	open_idle(&p25);
	CHECK(hrc_air.tx_queue(&c) && hrc_air.tx_queue(&c) && hrc_air.tx_begin());
	isr(IRQ_MODEM_RF_TX);
	slot();
	wait_hook = tap_in_flight;
	step();
	CHECK(!copy_in_flight_bad);
	slow_on = false;
	step();
	CHECK(!tx_pin && !copy_started());
}

// A tap that starts with the RF task preempting inside tap_start: the owner is published before the release can run
static void test_tap_preempted(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.tx_abort();
	hrc_air.close();
	CHECK(tx_pin);
	immediate = true;
	CHECK(hrc_tap_start());
	CHECK(copy_started() && !AIR->copy_wait && !tx_pin && !hrc_rfburst_pending());
	hrc_tap_stop();
	immediate = false;
}

static void close_in_restore(void) { hrc_air.close(); }

static void test_cancel_and_stale(void)
{
	// Closed inside the restore: no copy on a closed session
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.tx_abort();
	in_restore = close_in_restore;
	step();
	in_restore = NULL;
	CHECK(restore_calls == 2 && written == NULL && restore_bad == 0 && !air_on && !hrc_rfburst_pending() && done_evs == 0);
	// Closed with the RF-off unrun, the board's wait over, nothing came back: a new session starts normally
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	hrc_air.tx_abort();
	hrc_air.close();
	step();
	CHECK(!tx_pin && restore_calls == 1 && written == NULL && !hrc_rfburst_pending() && !air_on);
	CHECK(open_session(&p25) && copy_started() && restore_calls == 2 && restore_bad == 0 && written == &p25);
	hrc_air.close();
	// A rekey right after the end waits for the confirmed RF-off, and keys after it
	fresh(&board_wait);
	open_idle(&p25);
	tx_to(END_ABORT);
	air_tx_chunk_t c = chunk(4);
	CHECK(!hrc_air.tx_queue(&c) && !hrc_air.tx_begin());	// its TX_DONE is not out yet
	poll();
	CHECK(hrc_air.tx_queue(&c) && !hrc_air.tx_begin());
	step();
	CHECK(hrc_air.tx_queue(&c) && hrc_air.tx_begin());
	hrc_air.close();
}

// Every session waits on a board with an RF task. A board that switches its RF at once has nothing to wait for
static void test_other_sessions(void)
{
	fresh(&board_wait);
	open_idle(&nxdn);
	tx_to(END_ABORT);
	poll();
	CHECK(done_evs == 1 && !copy_started() && tx_pin && restore_calls == 0);
	step();
	CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && written == &nxdn && copy_started());
	hrc_air.close();

	fresh(&board_plain);
	open_idle(&p25);
	tx_to(END_ABORT);
	poll();
	CHECK(done_evs == 1 && !tx_pin && copy_started() && restore_calls == 0 && !AIR->copy_wait);
	key(false);			// and the next one keys
	CHECK(tx_pin);
	hrc_air.tx_abort();
	CHECK(!tx_pin && copy_started());
	hrc_air.close();
}

// What an operator does next: the over after an ended, aborted or stalled one transmits, and receive comes back after
// it, over and over. Pressed before the RF is off, the start is refused and leaves nothing behind
static void test_next_over(void)
{
	for (int how = 0; how < ENDS; how++) {
		fresh(&board_wait);
		open_idle(&p25);
		int ons = 0;
		for (int over = 1; over <= 3; over++) {
			tx_to(how);
			ons += how != END_NO_KEY;
			poll();
			CHECK(done_evs == over && on_calls == ons);
			air_tx_chunk_t c = chunk(over);
			CHECK(hrc_air.tx_queue(&c) && !hrc_air.tx_begin());
			CHECK(done_evs == over);		// a refused start is no transmission
			step();
			poll();
			CHECK(!tx_pin && restore_calls == over && restore_bad == 0 && copy_started() && done_evs == over);
			CHECK(hrc_air.tx_space() == HRC7000_AIR_TXQ);
		}
		key(true);
		CHECK(tx_pin && on_calls == ons + 1);
		hrc_air.tx_abort();
		step();
		CHECK(!tx_pin && copy_started());
		hrc_air.close();
	}
}

// The board's receive words follow the RF, not the session: closed with the RF still transmitting, nothing is written
// until the RF task has turned it off, and then it is the board's own. A new session before that has its own written
static void test_close_words(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	hrc_air.close();		// nothing pending: at once
	CHECK(restore_calls == 1 && written == NULL && restore_bad == 0);

	for (int aborted = 0; aborted < 2; aborted++) {
		fresh(&board_wait);
		open_idle(&p25);
		key(true);
		if (aborted) {
			hrc_air.tx_abort();
		}
		hrc_air.close();
		CHECK(tx_pin && restore_calls == 0 && written == &p25);
		step();
		CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && written == NULL && !hrc_rfburst_pending());

		fresh(&board_wait);
		open_idle(&p25);
		key(true);
		if (aborted) {
			hrc_air.tx_abort();
		}
		hrc_air.close();
		CHECK(open_session(&nxdn) && restore_calls == 0 && !copy_started());
		step();
		CHECK(!tx_pin && restore_calls == 1 && restore_bad == 0 && written == &nxdn && copy_started());
		hrc_air.close();
	}
}

// The modem task's watchdog finds the transmission stalled while another task aborts it, at every scheduler point of
// the abort: one TX_DONE, one RF-off, and the RF task runs only after the whole end
static void test_abort_whole(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	key(true);
	clock_us += 201000;		// the watchdog is due
	immediate = true;		// and the RF task preempts whatever lets it
	hrc_air.tx_abort();
	poll();
	poll();
	CHECK(done_evs == 1 && last_done_arg == 0 && AIR->st.stalls == 0);
	CHECK(!tx_pin && off_calls == 1 && restore_calls == 1 && restore_bad == 0 && copy_started());
	immediate = false;
	key(true);
	CHECK(tx_pin && on_calls == 2);
	hrc_air.tx_abort();
	step();
	hrc_air.close();
}

static int released;
static uint32_t released_token;
static void fake_release(uint32_t token) { released++; released_token = token; restore_bad += tx_pin; }

// The release API itself: no completion while the RF is keyed, whatever the order of publish and OFF request
static void test_release_waits_for_rf_off(void)
{
	fresh(&board_wait);
	open_idle(&p25);
	released = 0;
	key(true);
	CHECK(tx_pin && hrc_rfburst_release(77, fake_release));
	step();
	step();
	CHECK(released == 0 && tx_pin && hrc_rfburst_pending());
	hrc_rfburst_kick();
	step();
	CHECK(released == 0 && tx_pin);
	hrc_rfburst_switch(false, false, 0);	// the RF-off request
	step();
	CHECK(released == 1 && released_token == 77 && !tx_pin && restore_bad == 0 && !hrc_rfburst_pending());
	step();
	CHECK(released == 1);			// once
	// A newer release replaces one that has not run
	hrc_air.tx_abort();
	step();
	poll();
	key(true);
	CHECK(hrc_rfburst_release(78, fake_release) && hrc_rfburst_release(79, fake_release));
	hrc_rfburst_switch(false, false, 0);
	step();
	CHECK(released == 2 && released_token == 79);
	hrc_air.tx_abort();
	step();
	hrc_air.close();
}

// --- Every way an over can end or never start, by the core's own session (core/air/air_session.c), then the next over ---
// The core never cleans the provider's queue after a refusal or an end it did not ask for: only what the core calls is
// called here, so nothing in the test can stand in for a cleanup the provider owes (modem-hrc7000.md 10.5)

static air_session_t ses;
static uint8_t ses_hard[64];
static int over_id, over_chunks, over_sent;
static air_tx_chunk_t over_chunk(int id, int n) { return chunk(id * 16 + n); }

static void over_fill(void *ctx)
{
	(void)ctx;
	while (over_sent < over_chunks && air_session_tx_space(&ses) >= 144) {
		air_tx_chunk_t c = over_chunk(over_id, over_sent);
		CHECK(air_session_tx(&ses, c.syms, 0, 144));
		over_sent++;
	}
	if (over_sent == over_chunks) {
		air_session_tx_finish(&ses);
	}
}
static uint16_t no_frame(const air_frame_t *f, void *ctx) { (void)f; (void)ctx; return 0; }
static air_mode_t ses_mode = { .name = "test", .frame_syms = 144, .head_syms = 48, .lost_frames = 1, .head = no_frame };
static const air_session_ops_t ses_ops = { .tx_fill = over_fill };

static bool ses_open(void)
{
	ses_mode.profile = p25;
	return air_session_open(&ses, &hrc_air, &ses_mode, NULL, ses_hard, NULL, 144, &ses_ops, NULL);
}

static bool prime(int id, int chunks)
{
	over_id = id;
	over_chunks = chunks;
	over_sent = 0;
	return air_session_tx_prime(&ses);
}
static uint8_t queued(void) { return (uint8_t)(AIR->txq_head - AIR->txq_tail); }

// Nothing but this over's chunks in the queue, from its first one
static bool only_fresh(int id)
{
	for (int i = 0; i < queued(); i++) {
		air_tx_chunk_t c = over_chunk(id, i);
		if (memcmp(AIR->buf->txq[(uint8_t)(AIR->txq_tail + i) % HRC7000_AIR_TXQ].syms, c.syms, 144 / 4) != 0) {
			return false;
		}
	}
	return queued() > 0;
}

static void on_air_now(int id, int chunks)
{
	CHECK(prime(id, chunks) && air_session_tx_go(&ses));
	isr(IRQ_MODEM_RF_TX);
	step();
	CHECK(tx_pin);
}

typedef enum {
	OV_DONE,		// the last chunk went out
	OV_ABORT,		// aborted on air
	OV_ABORT_FILL,		// ... with the provider's call for more chunks not yet delivered
	OV_ABORT_UNKEYED,	// ... before the RF TX interrupt
	OV_STALL,		// timed out: the slot clock stops on air
	OV_STALL_FILL,		// ... with a call for more chunks not yet delivered
	OV_NO_KEY,		// timed out: the RF TX interrupt never comes
	OV_LEAVE,		// a mode change on air
	OV_RETUNE,		// a channel change on air: the core aborts, then retunes
	OV_CLOSE,		// the session closed on air, and one opened
	OV_REFUSED_RF,		// refused: the RF-off of the over before is unconfirmed
	OV_REFUSED_TWICE,
	OV_REFUSED_WAIT,	// refused: the RF is off, the receive copy is not back
	OV_REFUSED_MODE,	// refused: the chip left DMR between the prime and the start
	OV_PRIMED_ABORT,	// aborted before it was started (the board refused the key)
	OV_PRIMED_ABORT_RF,	// ... with an RF-off unconfirmed
	OV_PRIMED_LEAVE,	// a mode change before it was started, then aborted
	OV_PRIMED_RETUNE,	// a channel change before it was started
	OV_PRIMED_CLOSE,
	OV_PATHS
} over_path_t;

static void end_by(over_path_t how, int chunks)
{
	switch (how) {
	case OV_DONE:
		on_air_now(1, chunks);
		for (int i = 0; i < 20 && hrc7000_air_tx_active(AIR); i++) {
			slot();
			poll();
		}
		break;
	case OV_ABORT:
	case OV_RETUNE:
		on_air_now(1, chunks);
		air_session_tx_abort(&ses);
		if (how == OV_RETUNE) {
			air_session_retuned(&ses);
		}
		break;
	case OV_ABORT_FILL:
	case OV_STALL_FILL:
		on_air_now(1, chunks);
		for (int i = 0; i < 4; i++) {
			slot();		// chunks leave: the event asking for more waits for the modem task
		}
		if (how == OV_ABORT_FILL) {
			air_session_tx_abort(&ses);
		} else {
			clock_us += 201000;
		}
		break;
	case OV_ABORT_UNKEYED:
		CHECK(prime(1, chunks) && air_session_tx_go(&ses));
		air_session_tx_abort(&ses);
		break;
	case OV_STALL:
		on_air_now(1, chunks);
		clock_us += 201000;
		break;
	case OV_NO_KEY:
		CHECK(prime(1, chunks) && air_session_tx_go(&ses));
		clock_us += 201000;
		break;
	case OV_LEAVE:
		on_air_now(1, chunks);
		hrc_dmr_leave();
		poll();
		hrc_dmr_enter();
		break;
	case OV_CLOSE:
		on_air_now(1, chunks);
		air_session_close(&ses);
		CHECK(ses_open());
		break;
	case OV_REFUSED_RF:
	case OV_REFUSED_TWICE:
	case OV_PRIMED_ABORT_RF:
		on_air_now(1, chunks);
		air_session_tx_abort(&ses);
		poll();
		CHECK(air_session_tx_state(&ses) == AIR_TX_DONE && hrc_rfburst_pending());
		air_session_tx_clear(&ses);
		CHECK(prime(2, chunks));
		if (how == OV_PRIMED_ABORT_RF) {
			air_session_tx_abort(&ses);
			break;
		}
		CHECK(!air_session_tx_go(&ses) && air_session_tx_state(&ses) == AIR_TX_DONE && queued() == 0);
		if (how == OV_REFUSED_TWICE) {
			air_session_tx_clear(&ses);
			CHECK(prime(3, chunks) && only_fresh(3) && !air_session_tx_go(&ses) && queued() == 0);
		}
		break;
	case OV_REFUSED_WAIT:
		AIR->copy_wait = true;		// between the RF-off and the copy, where only the RF task runs
		CHECK(prime(1, chunks) && !air_session_tx_go(&ses) && queued() == 0);
		AIR->copy_wait = false;
		break;
	case OV_REFUSED_MODE:
		CHECK(prime(1, chunks));
		hrc_dmr_leave();
		CHECK(!air_session_tx_go(&ses) && queued() == 0);
		hrc_dmr_enter();
		break;
	case OV_PRIMED_ABORT:
	case OV_PRIMED_LEAVE:
	case OV_PRIMED_RETUNE:
		CHECK(prime(1, chunks));
		if (how == OV_PRIMED_LEAVE) {
			hrc_dmr_leave();
			hrc_dmr_enter();
		} else if (how == OV_PRIMED_RETUNE) {
			air_session_retuned(&ses);
		}
		air_session_tx_abort(&ses);
		break;
	default:
		CHECK(prime(1, chunks));
		air_session_close(&ses);
		CHECK(ses_open());
		break;
	}
}

static void test_every_path_then_next(void)
{
	for (int how = 0; how < OV_PATHS; how++) {
		// One chunk: its AIR_TX_LAST is queued before the start. Ten: the fill goes on, on the provider's events
		for (int chunks = 1; chunks <= 10; chunks += 9) {
			int was = failures;
			fresh(&board_wait);
			CHECK(ses_open());
			end_by((over_path_t)how, chunks);
			poll();
			bool reopened = how == OV_CLOSE || how == OV_PRIMED_CLOSE;
			CHECK(air_session_tx_state(&ses) == (reopened ? AIR_TX_IDLE : AIR_TX_DONE));
			air_session_tx_clear(&ses);
			step();
			poll();
			CHECK(!tx_pin && copy_started() && restore_bad == 0);	// receive is back
			CHECK(queued() == 0 && hrc_air.tx_space() == HRC7000_AIR_TXQ);
			// The next over: its own chunks only, on air to its last one, and receive again
			CHECK(prime(9, chunks) && only_fresh(9));
			uint32_t dones = AIR->st.tx_done;
			CHECK(air_session_tx_go(&ses));
			isr(IRQ_MODEM_RF_TX);
			step();
			CHECK(tx_pin);
			int sent = 0;
			for (int i = 0; i < 30 && hrc7000_air_tx_active(AIR); i++) {
				uint8_t tail = AIR->txq_tail;
				air_tx_chunk_t c = over_chunk(9, sent);
				bool next = queued() > 0 && memcmp(AIR->buf->txq[tail % HRC7000_AIR_TXQ].syms, c.syms, 144 / 4) == 0;
				slot();
				if (AIR->txq_tail != tail) {
					CHECK(next);	// the one that left for the air is this over's next
					sent++;
				}
				poll();
			}
			CHECK(over_sent == chunks && ses.stats.tx_underruns == 0);
			CHECK(sent == chunks && AIR->st.tx_done == dones + 1);
			CHECK(air_session_tx_state(&ses) == AIR_TX_DONE && !air_session_tx_failed(&ses));
			air_session_tx_clear(&ses);
			step();
			CHECK(!tx_pin && copy_started() && queued() == 0 && restore_bad == 0);
			air_session_close(&ses);
			if (failures != was) {
				printf("  (path %d, %d chunks)\n", how, chunks);
			}
		}
	}
}

int main(void)
{
	profiles();
	test_exits_in_order();
	test_wedged_rf_task();
	test_abort_voids_queued_on();
	test_restart_in_the_off_wait();
	test_direct_exits();
	test_key_up_in_flight();
	test_tap_preempted();
	test_cancel_and_stale();
	test_other_sessions();
	test_next_over();
	test_every_path_then_next();
	test_close_words();
	test_abort_whole();
	test_release_waits_for_rf_off();
	printf("hrc7000HandoffTest: %d checks, %d failures\n", checks, failures);
	return failures != 0;
}
