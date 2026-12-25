// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The HR_C7000 as an air interface provider and receive tap (see hrc7000_air.h; docs/spec/modem-hrc7000.md 10)
#include <stddef.h>
#include <string.h>
#include "hrc7000_air.h"

#if CONFIG_AIR	// the whole file
#if HRC7000_AIR_PCM
#include "air/air_syms.h"
#endif

#define WORK_MODE_PHY		C7_WORK_MODE_PHY	// timeslot mode: on air back to back with every slot sent (10.2)
#define L2_PHY_TX_MASTER	0x82u	// txen, tx_master_mode: own TX slot timing
#define L2_PASSIVE		0xC0u
#define TXRX_NONE		0x00u
#define TXRX_SEND		0x80u	// txnextsloten
#define TXRX_SYNC_RELEASE	0xC00000u	// b23, b22: release the receive and transmit slot syncs
#define SYS_PHY_RDY		(1u << 12)
#define BW_COPY			0x00u	// FM_BANDWIDTH: band-pass off (b6), 12.5 kHz receive, no pre-emphasis
#define DEV_COEF_NARROW		0x40A25u	// FM_DEV_COEF for 12.5 kHz receive (8.2)
#define RAM_HALF0		0x00u
#define RAM_HALF1		0x24u
#define SYS_LOOPS		4u

#define SLOT_US			30000u
#define SAMPLE_US		125u	// 8 kHz
#define HALF			HRC7000_FM_RX_SAMPLES	// samples per copy half
#define HALF_SYM_US		104u	// half a symbol at 4800 symbols/s: t_us is a symbol's center
#define TX_AIR_DELAY_US		5000u	// a slot set up at a boundary goes on air about 5 ms later (2.10)
#define STALL_US		200000u
#define AIR_RX_BACK_US		100000u	// the nudge's period while the RF-off is not confirmed
#define NO_KEY_US		200000u	// transmitting this long without an RF TX interrupt: dropped

_Static_assert((HRC7000_AIR_RING % HALF) == 0 && HRC7000_AIR_RING / HALF == 2, "the ring is two copy halves");

// The interrupt path runs from RAM on the SoC: flash busy time would add jitter to the 5 ms a slot boundary leaves for
// the next half (modem-hrc7000.md 9 #15). Host builds have no such section
#if defined(__csky__)
#define AIR_ISR		__attribute__((section(".ramfunc"), noinline))
#else
#define AIR_ISR
#endif

static inline void w(hrc7000_air_t *a, uint32_t off, uint32_t v) { hrc7000_wr(a->dev, off, v); }
static inline uint32_t r(hrc7000_air_t *a, uint32_t off) { return hrc7000_rd(a->dev, off); }
static inline uint32_t now(const hrc7000_air_t *a) { return a->ops->now_us(a->ops->ctx); }
static void lock(hrc7000_air_t *a) { if (a->ops->lock != NULL) a->ops->lock(a->ops->ctx); }
static void unlock(hrc7000_air_t *a) { if (a->ops->unlock != NULL) a->ops->unlock(a->ops->ctx); }
static AIR_ISR void notify(hrc7000_air_t *a) { if (a->ops->notify != NULL) a->ops->notify(a->ops->ctx); }

// --- Pure ---

#if HRC7000_AIR_PCM
// P25 and NXDN: the profiles the boards' sample paths are measured for. YSF keeps the physical layer, whose pulse is
// its own (root raised cosine, 0.2)
static bool pcm_profile(const air_profile_t *p)
{
	if (p->timing != AIR_TIMING_CONTINUOUS || p->levels != 4 || p->shape_param != 20) {
		return false;
	}
	if (p->shape == AIR_SHAPE_C4FM && !p->shaper) {
		return p->sym_rate == 4800 && p->dev_outer_hz == 1800;
	}
	return p->shape == AIR_SHAPE_RRC && p->shaper == 1 &&
	       ((p->sym_rate == 2400 && p->dev_outer_hz == 1050) ||
		(p->sym_rate == 4800 && p->dev_outer_hz == 2400));
}
#endif

uint32_t hrc7000_air_tx_fit(const air_profile_t *p)
{
#if HRC7000_AIR_PCM
	if (pcm_profile(p)) {
		return AIR_FIT_TX;	// the profile's own pulse at its own rate
	}
#endif
	if (p->timing != AIR_TIMING_CONTINUOUS || (p->levels != 2 && p->levels != 4)) {
		return 0;	// the chip keys slot by slot only as the DMR engine; its own slot clock is not the profile's
	}
	uint32_t f = AIR_FIT_TX;
	if (p->sym_rate == 2400u) {
		f |= AIR_FIT_RATE_DOUBLED | AIR_FIT_SHAPE_APPROX;	// the pulse filter is the 4800 one
	} else if (p->sym_rate != 4800u) {
		return 0;
	}
	if (p->shape != AIR_SHAPE_RRC || p->shape_param != 20u) {
		f |= AIR_FIT_SHAPE_APPROX;	// the chip's own DMR pulse: root raised cosine, roll-off 0.2
	}
	// The modulation bytes scale from a byte calibrated near 0x4A at 1944 Hz: 1 to 255 covers about 26 Hz to 6.7 kHz
	if (p->dev_outer_hz < 100u || p->dev_outer_hz > 6000u) {
		f |= AIR_FIT_DEV_APPROX;
	}
	return f;
}

static uint32_t scale_byte(uint32_t b, uint16_t dev)
{
	uint32_t v = (b * dev + HRC7000_AIR_DMR_DEV_HZ / 2u) / HRC7000_AIR_DMR_DEV_HZ;
	return v < 1u ? 1u : v > 255u ? 255u : v;
}

uint32_t hrc7000_air_mod_bias(const air_profile_t *p, uint32_t dmr_mod_bias)
{
	uint32_t mod2 = scale_byte((dmr_mod_bias >> 8) & 0xFFu, p->dev_outer_hz);
	uint32_t mod1 = scale_byte(dmr_mod_bias & 0xFFu, p->dev_outer_hz);
	return (dmr_mod_bias & 0xFFFF0000u) | mod2 << 8 | mod1;
}

// A transmission nobody has ended yet
static AIR_ISR bool on_air(const hrc7000_air_t *a)
{
	return a->tx != HRC7000_AIR_RX && a->tx != HRC7000_AIR_STOP;
}

// --- Queues (free-running indexes: a power of two) ---

// TX_SPACE events in a row are one (the count is tx_space's), and the last place is kept for TX_DONE: the core's TX
// off waits on it
static AIR_ISR void ev_push_arg(hrc7000_air_t *a, uint8_t kind, uint32_t t, uint8_t arg)
{
	uint8_t used = (uint8_t)(a->ev_head - a->ev_tail);
	if (kind == AIR_EV_TX_SPACE && used > 0 && a->evq[(uint8_t)(a->ev_head - 1u) % HRC7000_AIR_EVQ].kind == kind) {
		return;
	}
	if (used >= HRC7000_AIR_EVQ - (kind == AIR_EV_TX_DONE ? 0u : 1u)) {
		a->st.ev_overflow++;
		return;
	}
	hrc7000_air_ev_t *e = &a->evq[a->ev_head % HRC7000_AIR_EVQ];
	e->kind = kind;
	e->arg = arg;
	e->t_us = t;
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->ev_head++;
}

static AIR_ISR void ev_push(hrc7000_air_t *a, uint8_t kind, uint32_t t)
{
	ev_push_arg(a, kind, t, 0);
}

static uint8_t txq_count(const hrc7000_air_t *a)
{
	return (uint8_t)(a->txq_head - a->txq_tail);
}

static bool last_queued(const hrc7000_air_t *a)
{
	return txq_count(a) > 0 && (a->buf->txq[(uint8_t)(a->txq_head - 1u) % HRC7000_AIR_TXQ].flags & AIR_TX_LAST) != 0;
}

// The one place an over's chunks are dropped (modem-hrc7000.md 10.5): its end (tx_stop), its refusal (tx_begin_in) and
// an abort before it started. The core drops nothing itself, and one chunk left here goes out first in the next over, or
// refuses the next over's chunks if it was an AIR_TX_LAST. With the lock held
static AIR_ISR void txq_drop(hrc7000_air_t *a)
{
	a->txq_tail = a->txq_head;
	a->end_req = false;
}

// --- The receive copy (10.1) ---

// The time of sample i: the halves are whole in the ring, each stamped when its interrupt came
static uint32_t sample_time(const hrc7000_air_t *a, uint32_t i)
{
	return a->t_half[(i / HALF) % 2u] + (i % HALF) * SAMPLE_US;
}

// The chip from DMR to the copy set-up: the FM receive path on the RF chip's DMR output, band-pass and playback off
static AIR_ISR void copy_on(hrc7000_air_t *a)
{
	if (!a->chip_saved) {
		a->saved_mask = r(a, C7_SYS_INTERP_MASK);
		a->saved_bw = r(a, C7_FM_BANDWIDTH);
		a->saved_coef = r(a, C7_FM_DEV_COEF);
		a->chip_saved = true;
	}
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
	w(a, C7_LAYER2_SLOTON, 0);
	w(a, C7_LAYER2_CONTROL, L2_PASSIVE);
	w(a, C7_FM_PTT, 0);
	// Rule 1 (hal_air.h): the copy goes to the codec DAC too while FM playback is on. Off before the mode changes
	hrc7000_audio_bits(a->dev, 0, C7_AUDIO_FM_PLAY);
	w(a, C7_FM_BANDWIDTH, BW_COPY);
	w(a, C7_FM_DEV_COEF, DEV_COEF_NARROW);
	w(a, C7_WORK_MODE, C7_WORK_MODE_FM);
	w(a, C7_SYS_INTERP_CLEAR, C7_SYS_FM_RX | SYS_PHY_RDY);
	w(a, C7_SYS_INTERP_MASK, C7_SYS_FM_RX | SYS_PHY_RDY);
	a->gap = true;		// the next half does not follow what the ring holds
	a->copy_wait = false;
	a->t_copy = now(a);
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->copy = true;
}

// The interrupt mask as it was before the session. Only power-on sets it otherwise, so it goes back whatever mode the
// chip is in now; the FM bits only in DMR (an FM entry writes its own)
static void restore(hrc7000_air_t *a, bool fm_bits)
{
	if (a->chip_saved) {
		w(a, C7_SYS_INTERP_MASK, a->saved_mask);
		if (fm_bits) {
			w(a, C7_FM_BANDWIDTH, a->saved_bw);
			w(a, C7_FM_DEV_COEF, a->saved_coef);
		}
		a->chip_saved = false;
	}
}

// Back to the DMR receive set-up the slot engine starts from (it restarts its receiver after)
static void copy_off(hrc7000_air_t *a)
{
	a->copy = false;
	restore(a, true);
	w(a, C7_SYS_INTERP_CLEAR, C7_SYS_FM_RX | SYS_PHY_RDY);
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
	w(a, C7_WORK_MODE, C7_WORK_MODE_FM);	// through FM, as every DMR entry: resets the state machine (5.1)
	w(a, C7_WORK_MODE, C7_WORK_MODE_DMR);
	w(a, C7_LAYER2_CONTROL, L2_PASSIVE);
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_SYNC_RELEASE);
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
}

// A half is full (system interrupt bit 14): into the ring, or dropped when the task has not made room
static AIR_ISR void take_half(hrc7000_air_t *a, uint32_t t)
{
	uint32_t h = a->head;
	bool lent = false;
#if HRC7000_AIR_PCM
	lent = a->pcm_busy;	// the task is still in the ended transmission's state, in this memory
#endif
	if (lent || h - a->tail > HRC7000_AIR_RING - HALF) {
		a->st.overruns++;
		a->gap = true;		// the samples after the ring's are not the next ones
		a->t_copy = t;		// a half came: the reader, not the copy, is behind (a tap nobody reads for a while)
		return;
	}
	if (hrc7000_fm_rx_audio(a->dev, &a->buf->ring[h % HRC7000_AIR_RING]) == 0) {
		a->st.no_half++;
		return;
	}
	a->t_half[(h / HALF) % 2u] = t - (HALF - 1u) * SAMPLE_US;
	a->gap_half[(h / HALF) % 2u] = a->gap;	// the task's receiver starts over at this half
	a->gap = false;
	a->t_copy = t;		// a half taken holds the watchdog off; an interrupt with no half (no_half) does not
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->head = h + HALF;
	a->st.halves++;
}

// --- Transmit (10.2) ---

static inline volatile uint8_t *half_ram(hrc7000_air_t *a, uint8_t h)
{
	return &a->dev->buf[C7_TX_RAM + (h == 0 ? RAM_HALF0 : RAM_HALF1)];
}

// The last byte a boundary held back, written at the next one: the chip reads a half's last byte after the boundary
// that rewrites the half, so written with the rest it went out with the chunk two slots later (10.2)
static AIR_ISR void last_byte_out(hrc7000_air_t *a)
{
	if (a->last_due) {
		half_ram(a, a->last_half)[HRC7000_AIR_HALF_BYTES - 1] = a->last_byte;
		a->last_due = false;
	}
}

// The TX RAM half the next slot reads: the chunk, idle after its last symbol; NULL = all idle. late: the last byte
// waits for the next boundary (last_byte_out)
static AIR_ISR void fill_half(hrc7000_air_t *a, const air_tx_chunk_t *c, bool late)
{
	volatile uint8_t *ram = half_ram(a, a->half);
	uint16_t n = c == NULL ? 0 : c->nsyms > HRC7000_AIR_SYMS ? HRC7000_AIR_SYMS : c->nsyms;
	uint8_t idle = a->p->idle;

	for (uint16_t i = 0; i < HRC7000_AIR_HALF_BYTES; i++) {
		uint8_t b = idle;
		if (4u * i + 4u <= n) {
			b = c->syms[i];
		} else if (4u * i < n) {
			// The chunk ends inside this byte: idle after its last symbol
			uint8_t keep = (uint8_t)(0xFFu << (8u - 2u * (n - 4u * i)));
			b = (uint8_t)((c->syms[i] & keep) | (idle & (uint8_t)~keep));
		}
		if (late && i == HRC7000_AIR_HALF_BYTES - 1) {
			a->last_byte = b;
			a->last_half = a->half;
			a->last_due = true;
		} else {
			ram[i] = b;
		}
	}
	a->half ^= 1u;		// only the half the next slot reads: writing both corrupted the end of the slot on air
}

static AIR_ISR void write_half(hrc7000_air_t *a, const air_tx_chunk_t *c)
{
	fill_half(a, c, true);
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_SEND);
	a->st.tx_slots++;
}

#if HRC7000_AIR_PCM
// --- Shaped transmit (10.3): P25 and NXDN as samples through the FM transmit buffers ---

// The chip plays two 32 ms halves of TX RAM in turn, high byte first like the FM receive copy, and raises system
// interrupt bit 15 when it takes up the next one. The interrupt only hands the free half on; the modem task fills it
// The interrupt's part runs from flash, unlike 10.2's: it has 32 ms, not 5
#define PCM_ISR			__attribute__((noinline))	// inlined, it would go to RAM with its caller
#define PCM_HALF_US		(HALF * SAMPLE_US)
#define PCM_STALL_US		(4u * PCM_HALF_US)
#define PCM_NO_KEY_US		(5u * PCM_HALF_US)
#define PCM_SLEW_US		8u		// a half: 250 ppm, more than the two clocks differ
#define PCM_IRQ			(1u << 15)
#define PCM_SOURCE		1u		// AUDIO_CONTROL b0: the FM modulator plays TX RAM
#define PCM_DEV_COEF		0x0F0A25u	// FM_DEV_COEF the board's counts per kHz were measured at
#define PCM_RAM			(C7_TX_RAM + 0x30u)
#define PCM_AUDIO_BITS		(PCM_SOURCE | C7_AUDIO_FM_PLAY | C7_AUDIO_RING_PLAY | C7_AUDIO_SIDETONE)
#define PCM_DECIMATE		3u		// the pulse filter runs at 24 kHz, 5 or 10 samples a symbol
_Static_assert(PCM_RAM + 4u * HALF <= C7_RX_RAM, "the FM transmit buffer overlaps the receive RAM");
_Static_assert(sizeof(hrc7000_air_pcm_t) <= HRC7000_AIR_RING * sizeof(int16_t),
	       "the shaped transmit state no longer fits the receive ring");

// Silence in a half: what goes on air where the task doesn't fill it in time
static PCM_ISR void pcm_silence(hrc7000_air_t *a, uint8_t half)
{
	volatile uint8_t *ram = &a->dev->buf[PCM_RAM + (half - 1u) * HALF * 2u];
	for (unsigned i = 0; i < 2u * HALF; i++) {
		ram[i] = 0;
	}
}

// Its state takes the receive ring, idle while the chip sends: the copy is off before it is written, and take_half
// leaves the ring alone while pcm_busy. False (nothing changed but the ring): the profile has no sample path here
static bool pcm_begin(hrc7000_air_t *a)
{
	hrc7000_air_pcm_t *p = &a->buf->pcm;
	const hal_baseband_t *path = a->tx_path != NULL && pcm_profile(a->p) ? a->tx_path(a->p) : NULL;
	if (path == NULL || air_softmodem_tx_filter_fit(a->p, path) == 0) {
		return false;
	}
	a->copy = false;
	a->tail = a->head;
	memset(p, 0, sizeof(*p));
	(void)air_softmodem_tx_filter_open(&p->filter, a->p, path);	// the fit is checked
	p->mask = r(a, C7_SYS_INTERP_MASK);
	p->bw = r(a, C7_FM_BANDWIDTH);
	p->coef = r(a, C7_FM_DEV_COEF);
	p->mod = r(a, C7_FM_MOD);
	p->audio = a->dev->audio_ctl & PCM_AUDIO_BITS;

	a->tick_any = a->pa = a->underrun = false;
	a->lead = 1;		// one idle half after the silent ones
	w(a, C7_SYS_INTERP_MASK, 0);
	w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
	w(a, C7_LAYER2_SLOTON, 0);
	w(a, C7_FM_PTT, 0);
	w(a, C7_WORK_MODE, C7_WORK_MODE_FM);
	w(a, C7_FM_MOD, p->mod & ~0x1Fu);	// no sub-audio or signaling
	w(a, C7_FM_BANDWIDTH, 0);		// no speech band-pass or pre-emphasis
	w(a, C7_FM_DEV_COEF, PCM_DEV_COEF);
	hrc7000_audio_bits(a->dev, PCM_SOURCE, PCM_AUDIO_BITS);
	pcm_silence(a, 1);
	pcm_silence(a, 2);
	w(a, C7_SYS_INTERP_CLEAR, PCM_IRQ | SYS_PHY_RDY | C7_SYS_FM_RX);
	w(a, C7_SYS_INTERP_MASK, PCM_IRQ);
	a->t_begin = now(a);
	w(a, C7_FM_PTT, 1);
	a->pcm_on = true;
	// lock() masks the modem interrupts, but the modem task can still poll here: START last, or its watchdog would
	// end a half set up transmitter on an old start time
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->tx = HRC7000_AIR_START;
	return true;
}

// The chip's FM set-up back as pcm_begin found it
static PCM_ISR void pcm_release(hrc7000_air_t *a)
{
	hrc7000_air_pcm_t *p = &a->buf->pcm;
	a->pcm_on = false;
	w(a, C7_FM_PTT, 0);
	w(a, C7_SYS_INTERP_MASK, p->mask);
	w(a, C7_SYS_INTERP_CLEAR, PCM_IRQ);
	w(a, C7_FM_MOD, p->mod);
	w(a, C7_FM_BANDWIDTH, p->bw);
	w(a, C7_FM_DEV_COEF, p->coef);
	hrc7000_audio_bits(a->dev, p->audio, PCM_AUDIO_BITS);
	a->tail = a->head;	// the ring held the state above
}
#endif

// No symbols in time: idle goes out, one event for a run of it
static AIR_ISR void underrun(hrc7000_air_t *a, uint32_t t)
{
	a->st.tx_underruns++;
	if (!a->underrun) {
		a->underrun = true;
		ev_push(a, AIR_EV_TX_UNDERRUN, t);
	}
}

// Handoff tokens: unique across sessions (the session's memory is cleared at each open), never 0
static uint32_t token_seq;

// A transmission ended, or the receive copy is to start while the board's RF-off is unconfirmed, and the board's RF-off,
// receive filter and the copy come next, one after the other (ops rx_wait, rx_hold): the token names this wait. The
// completion (hrc7000_air_rf_released) and every cancellation check it under the lock
static AIR_ISR void handoff_cancel(hrc7000_air_t *a)
{
	a->handoff = 0;
	a->copy_wait = false;
}

// Publish a wait and release it to the board's RF task, as the last thing the caller does: the task may preempt it
static AIR_ISR void handoff_open(hrc7000_air_t *a)
{
	a->t_wait = now(a);
	if (++token_seq == 0) {
		token_seq = 1;
	}
	a->handoff = token_seq;
	a->copy_wait = true;
	__atomic_thread_fence(__ATOMIC_RELEASE);	// published before the board can be told
	a->ops->rf_release(a->ops->ctx, a->handoff);
}

// The receive copy starts (a session opens or resumes, or a tap starts). The board's RF-off is owned by the board, not by
// a session: while it is unconfirmed (rx_hold: a transmission any session cut short, a key-up still queued, a release
// not yet completed) the copy waits for the board like the end of a transmission does, whatever closed or suspended
// that session. With the RF off, the session's receive filter is written here
static void copy_start(hrc7000_air_t *a)
{
	if (a->ops->rx_hold != NULL && a->ops->rx_hold(a->ops->ctx)) {
		handoff_open(a);
		return;
	}
	if (a->ops->rx_restore != NULL) {
		a->ops->rx_restore(a->ops->ctx);
	}
	copy_on(a);
}

// One end per transmission: the first to ask (the last chunk's boundary, an abort, a watchdog, a close) claims it. The
// lock masks only the modem interrupts, so the modem task can preempt an abort at any point of it: the check and the
// claim are one step, and from there everyone else finds HRC7000_AIR_STOP and leaves the transmission alone
static AIR_ISR bool stop_claim(hrc7000_air_t *a)
{
	uint32_t (*enter)(void) = a->dev->crit_enter;
	void (*leave)(uint32_t) = a->dev->crit_exit;
	uint32_t s = enter != NULL ? enter() : 0;
	bool mine = on_air(a);
	if (mine) {
		a->tx = HRC7000_AIR_STOP;
		__atomic_thread_fence(__ATOMIC_RELEASE);
	}
	if (leave != NULL) {
		leave(s);
	}
	return mine;
}

// The transmission ends now, once: PA off, the queue dropped, the chip's receive set-up back, TX_DONE (chip: the
// registers may be written). With a board that waits (ops rx_wait) the receive copy is not here: the RF-off must have
// run first and the board's receive filter be written (handoff above). The board's RF task may run, even preempting
// this code, from the release at the very end: everything else is done and published before it
static AIR_ISR void tx_stop(hrc7000_air_t *a, uint32_t t, bool chip, bool stalled)
{
	if (!stop_claim(a)) {
		return;
	}
	a->st.stalls += stalled ? 1u : 0u;
	bool hand = chip && (a->fit & AIR_FIT_RX) != 0 && !a->suspended && a->ops->rx_wait != NULL &&
		    a->ops->rx_wait(a->ops->ctx);
	if (chip) {
		w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
	}
	if (a->pa) {
		a->ops->rf(a->ops->ctx, false);	// a request: the board's RF task runs it
	}
	txq_drop(a);
	a->ended = true;	// before the state: a TX_SPACE still to deliver has the core queue more for this over
	a->last_due = false;
#if HRC7000_AIR_PCM
	if (a->pcm_on) {
		pcm_release(a);
	}
#endif
	if (chip) {
		if (a->mod_saved) {
			w(a, C7_RF_MOD_BIAS, a->mod_bias);
		}
		if (hand) {
			// the copy comes with the handoff's completion
		} else if ((a->fit & AIR_FIT_RX) != 0 && !a->suspended) {
			copy_on(a);	// receiving again: the soft modem starts over at the gap
		} else {
			w(a, C7_LAYER2_CONTROL, L2_PASSIVE);
			w(a, C7_WORK_MODE, C7_WORK_MODE_FM);
		}
	}
	hrc7000_air_tx_pre_on(a->dev, false, chip && a->mod_saved);	// the board's again, for its DMR bursts
	a->mod_saved = false;
	a->pa = false;
	if (hand) {
		a->copy_wait = true;	// before the state: no key-up in between finds it receiving
		a->t_wait = now(a);
	}
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->tx = HRC7000_AIR_RX;
	a->st.tx_done++;
	// TX_DONE does not wait for the board: the core's TX off (and its time-out's) follows it and cuts the PA on its own
	ev_push_arg(a, AIR_EV_TX_DONE, t, stalled ? 1u : 0u);
	if (hand) {
		handoff_open(a);	// last: the board's RF task may preempt from here, finding the stop complete
	}
}

#if HRC7000_AIR_PCM
// The chip took up a half: FM_ADDR_SW names the free one. The halves alternate every 32 ms by the chip's clock, however
// late the interrupt is served (up to a whole half: then the next one is due). So t_tick is when the half was due, not
// when it was served, or one late service would take its lateness from the next. The half named tells how many went by:
// the other one is 1 (or 3, two interrupts lost), the same one 2 (one lost). Anything else on air ends the
// transmission; before the key the sequence starts over, and the watchdog ends it if the clock never runs
static PCM_ISR void pcm_tick(hrc7000_air_t *a, uint32_t t)
{
	hrc7000_air_pcm_t *p = &a->buf->pcm;
	uint8_t sw = (uint8_t)(r(a, C7_FM_ADDR_SW) & 3u);
	bool named = sw == 1u || sw == 2u;
	uint32_t since = t - a->t_tick, halves = 0;	// 0: not in turn

	if (a->tick_any) {
		bool same = named && sw == p->last;
		if ((same ? t - p->served : since) < PCM_HALF_US / 2u) {
			return;		// the same half's interrupt again
		}
		if (same) {
			halves = since >= 3u * PCM_HALF_US / 2u ? 2u : 0;
		} else if (named) {
			halves = since < 5u * PCM_HALF_US / 2u ? 1u : since < PCM_STALL_US ? 3u : 0;
		}
	}
	p->served = t;
	if (!a->pa && halves != 1u) {
		a->tick_any = named;	// the first one can be the chip's initial request: the key waits for the next in turn
		a->t_tick = t;
		p->last = sw;
		return;
	}
	if (halves == 0) {
		tx_stop(a, t, true, true);
		return;
	}
	uint32_t due = a->t_tick + halves * PCM_HALF_US, late = t - due;
	// Never served early, so an early one is the timer's clock behind the chip's. The other way it follows slowly
	a->t_tick = (int32_t)late < 0 ? t : due + (late < PCM_SLEW_US ? late : PCM_SLEW_US);
	p->last = sw;
	if (p->drain != 0 && --p->drain == 0) {
		tx_stop(a, t, true, false);
		return;
	}
	if (p->free != 0) {
		underrun(a, t);		// the task was late: the half now playing is silence, and the call goes on
	}
	pcm_silence(a, sw);
	p->free = sw;
	if (!a->pa) {
		a->ops->rf(a->ops->ctx, true);
		a->ops->pa_arm(a->ops->ctx);
		a->pa = true;
	}
}

// The next symbol for the filter; sample: its place in the half being filled, which plays from the next tick on
static uint8_t pcm_symbol(hrc7000_air_t *a, uint16_t sample)
{
	hrc7000_air_pcm_t *p = &a->buf->pcm;
	if (a->tx == HRC7000_AIR_LAST || a->tx == HRC7000_AIR_TAIL) {
		return AIR_SOFTMODEM_TX_NONE;
	}
	if (a->lead == 0 && txq_count(a) > 0) {
		const air_tx_chunk_t *c = &a->buf->txq[a->txq_tail % HRC7000_AIR_TXQ];
		uint8_t sym = air_sym_get(c->syms, p->pos++);
		if (a->tx == HRC7000_AIR_START) {
			uint32_t delay = (1000000u * p->filter.lead + 500000u) / a->p->sym_rate;	// a symbol's center
			ev_push(a, AIR_EV_TX_STARTED, a->t_tick + PCM_HALF_US + SAMPLE_US * sample + delay);
			a->tx = HRC7000_AIR_RUN;
		}
		a->underrun = false;
		if (p->pos == c->nsyms) {
			if ((c->flags & AIR_TX_LAST) != 0) {
				a->tx = HRC7000_AIR_LAST;
			}
			p->pos = 0;
			a->txq_tail++;
			ev_push(a, AIR_EV_TX_SPACE, a->t_tick);
		}
		return sym;
	}
	if (a->lead == 0) {
		if (a->end_req) {
			a->tx = HRC7000_AIR_LAST;
			return AIR_SOFTMODEM_TX_NONE;
		}
		if (!a->underrun) {
			underrun(a, a->t_tick + PCM_HALF_US + SAMPLE_US * sample);
		}
	}
	return air_sym_get(&a->p->idle, p->idle_at++ & 3u);
}

// The free half filled (modem task, inside lock()). The filter runs on across symbols, chunks and halves; every third
// of its 24 kHz samples goes out, its band ending below 3 kHz. Another task can still end the transmission here
static void pcm_fill(hrc7000_air_t *a)
{
	hrc7000_air_pcm_t *p = &a->buf->pcm;
	a->pcm_busy = true;
	__atomic_thread_fence(__ATOMIC_SEQ_CST);
	if (!a->pcm_on || p->free == 0) {
		a->pcm_busy = false;
		return;
	}
	bool tail = a->tx == HRC7000_AIR_LAST;	// the last symbol went into the half before: this one has the filter's rest
	volatile uint8_t *ram = &a->dev->buf[PCM_RAM + (p->free - 1u) * HALF * 2u];
	for (uint16_t i = 0; i < HALF && a->pcm_on; i++) {
		if (p->at >= p->n) {
			p->at = (uint8_t)(p->at - p->n);
			p->n = air_softmodem_tx_sym(&p->filter, pcm_symbol(a, i), p->samples);
		}
		uint16_t v = (uint16_t)p->samples[p->at];
		ram[2u * i] = (uint8_t)(v >> 8);
		ram[2u * i + 1u] = (uint8_t)v;
		p->at = (uint8_t)(p->at + PCM_DECIMATE);
	}
	if (a->pcm_on) {
		p->free = 0;
		a->st.tx_slots++;
		if (tail) {
			a->tx = HRC7000_AIR_TAIL;
			p->drain = 2;	// the other half ends at the next tick, this one at the tick after
		}
		if (a->lead > 0) {
			a->lead--;
			// A half takes more symbols than a chunk has: room said now, so a framer that started with one whole
			// chunk hands over its next before the first half with payload
			if (txq_count(a) < HRC7000_AIR_TXQ) {
				ev_push(a, AIR_EV_TX_SPACE, a->t_tick);
			}
		}
	}
	a->pcm_busy = false;
}
#endif

// A slot boundary: set up the slot that goes on air about 5 ms from now
static AIR_ISR void boundary(hrc7000_air_t *a, uint32_t t)
{
	if (a->tick_any && t - a->t_tick < SLOT_US / 2u) {
		return;		// the second interrupt of the same slot
	}
	a->tick_any = true;
	a->t_tick = t;
	last_byte_out(a);	// first thing: its half was set up at the boundary before
	if (a->tx == HRC7000_AIR_START && (!a->pa || a->lead > 0)) {
		// The RF chain is not modulating yet: idle until it is (the queue waits, no underrun)
		if (a->pa) {
			a->lead--;
		}
		write_half(a, NULL);
		return;
	}
	switch (a->tx) {
	case HRC7000_AIR_TAIL:
		tx_stop(a, t, true, false);	// the idle slot after the last chunk is on air: the PA ramps down in it
		return;
	case HRC7000_AIR_LAST:
		write_half(a, NULL);
		a->tx = HRC7000_AIR_TAIL;
		return;
	default:
		break;
	}
	if (txq_count(a) > 0) {
		air_tx_chunk_t *c = &a->buf->txq[a->txq_tail % HRC7000_AIR_TXQ];
		bool last = (c->flags & AIR_TX_LAST) != 0;
		write_half(a, c);
		__atomic_thread_fence(__ATOMIC_RELEASE);
		a->txq_tail++;
		a->underrun = false;
		if (a->tx == HRC7000_AIR_START) {
			ev_push(a, AIR_EV_TX_STARTED, t + TX_AIR_DELAY_US + HALF_SYM_US);
		}
		a->tx = last ? HRC7000_AIR_LAST : HRC7000_AIR_RUN;
		ev_push(a, AIR_EV_TX_SPACE, t);
	} else if (a->end_req) {
		write_half(a, NULL);	// the last chunk is on air in the slot now starting
		a->tx = HRC7000_AIR_TAIL;
	} else {
		write_half(a, NULL);
		underrun(a, t + TX_AIR_DELAY_US);
	}
}

// --- Interrupts ---

AIR_ISR void hrc7000_air_isr_sys(hrc7000_air_t *a)
{
	uint32_t t = now(a), seen = 0;
	bool any = false;

	for (uint32_t n = 0; n < SYS_LOOPS; n++) {
		uint32_t list = r(a, C7_SYS_INTERP_LIST);
		if (list == 0) {
			break;
		}
		w(a, C7_SYS_INTERP_CLEAR, list);	// else the line stays up and nothing later interrupts
		// Each event once per entry: a half takes 32 ms to fill and a slot 30 ms, so a bit set again within one entry
		// is the same event, read before its clear took
		uint32_t fresh = list & ~seen;
		seen |= list;
#if HRC7000_AIR_PCM
		if (a->pcm_on) {
			if ((fresh & PCM_IRQ) != 0) {
				pcm_tick(a, t);
				any = true;
			}
			continue;
		}
#endif
		if ((fresh & C7_SYS_FM_RX) != 0 && a->copy) {
			take_half(a, t);
			any = true;
		}
		if ((fresh & SYS_PHY_RDY) != 0 && on_air(a)) {
			boundary(a, t);
			any = true;
		}
	}
	if (any) {
		notify(a);
	}
}

AIR_ISR void hrc7000_air_isr_timeslot(hrc7000_air_t *a)
{
	w(a, C7_INTERP_CLEAR, C7_INT_TS_TX | C7_INT_TS_RX);
#if HRC7000_AIR_PCM
	if (a->pcm_on) {
		return;
	}
#endif
	if (on_air(a)) {
		boundary(a, now(a));
		notify(a);
	}
}

AIR_ISR void hrc7000_air_isr_rftx(hrc7000_air_t *a)
{
	w(a, C7_INTERP_CLEAR, C7_INT_RF_TX);
#if HRC7000_AIR_PCM
	if (a->pcm_on) {
		return;
	}
#endif
	// Once per key-up, the RF TX lead before the first slot sent: the board's TX on runs from it, then held to the end
	if (on_air(a) && !a->pa) {
		a->ops->rf(a->ops->ctx, true);
		a->ops->pa_arm(a->ops->ctx);
		a->pa = true;
	}
}

// --- Task side ---

void hrc7000_air_init(hrc7000_air_t *a, hrc7000_t *dev, const hrc7000_dmr_ops_t *ops, hrc7000_air_buf_t *buf,
		      air_softmodem_t *sm, const hal_baseband_t *tap_desc)
{
	memset(a, 0, sizeof(*a));
	a->tap_desc = tap_desc;
	a->dev = dev;
	a->ops = ops;
	a->buf = buf;
	a->sm = sm;
}

bool hrc7000_air_tap_start(hrc7000_air_t *a)
{
	if (a->open || a->tap) {
		return false;
	}
	lock(a);
	a->tap = true;
	a->head = a->tail = 0;
	memset(&a->st, 0, sizeof(a->st));
	copy_start(a);	// not while a board's RF-off is unconfirmed
	unlock(a);
	return true;
}

uint16_t hrc7000_air_tap_read(hrc7000_air_t *a, int16_t *buf, uint16_t max)
{
	if (!a->tap) {
		return 0;
	}
	uint32_t t = a->tail, n = a->head - t;
	__atomic_thread_fence(__ATOMIC_ACQUIRE);
	if (n > max) {
		n = max;
	}
	for (uint32_t i = 0; i < n; i++) {
		buf[i] = a->buf->ring[(t + i) % HRC7000_AIR_RING];
	}
	__atomic_thread_fence(__ATOMIC_RELEASE);
	a->tail = t + n;
	return (uint16_t)n;
}

uint32_t hrc7000_air_tap_time(const hrc7000_air_t *a)
{
	return sample_time(a, a->tail);
}

void hrc7000_air_tap_stop(hrc7000_air_t *a)
{
	lock(a);
	if (a->tap) {
		handoff_cancel(a);
		if (!a->suspended) {
			copy_off(a);
		} else {
			restore(a, false);
		}
		a->tap = false;
		a->suspended = false;
	}
	unlock(a);
}

// The soft modem's chunks to the session's callback (task level, inside hrc7000_air_poll)
static void sm_out(const air_chunk_t *c, void *ctx)
{
	hrc7000_air_t *a = ctx;
	air_event_cb_t cb = a->cb;

	a->st.chunks++;
	if (cb != NULL) {
		air_event_t ev = { .kind = AIR_EV_RX, .t_us = c->t_us, .arg = 0, .chunk = c };
		cb(&ev, a->cb_ctx);
	}
}

// Outlives the sessions' memory, which init clears
static uint32_t sessions;

bool hrc7000_air_open(hrc7000_air_t *a, const air_profile_t *p, uint32_t fit, air_event_cb_t cb, void *ctx)
{
	if (fit == 0 || cb == NULL || a->open || a->tap) {
		return false;
	}
	if ((fit & AIR_FIT_RX) != 0
	    && (!air_softmodem_rx_open(a->sm, p, HRC7000_AIR_RATE_HZ, 0, 0, sm_out, a)
		|| (a->tap_desc != NULL && !air_softmodem_rx_path(a->sm, a->tap_desc)))) {
		return false;
	}
	lock(a);
	a->p = p;
	a->cb = cb;
	a->session = ++sessions;
	a->cb_ctx = ctx;
	a->fit = fit;
	a->ev_head = a->ev_tail = 0;
	a->txq_head = a->txq_tail = 0;
	a->tx = HRC7000_AIR_RX;
	a->pa = false;
	a->end_req = false;
	a->ended = false;
	a->mod_saved = false;
	a->suspended = false;
	a->copy_wait = false;
	a->handoff = 0;
	a->restoring = 0;
	a->head = a->tail = 0;
	memset(&a->st, 0, sizeof(a->st));
	a->open = true;		// before the copy: the board's completion of a wait checks it
	if ((fit & AIR_FIT_RX) != 0) {
		copy_start(a);
	} else {
		hrc7000_audio_bits(a->dev, 0, C7_AUDIO_FM_PLAY);	// rule 1 without the copy too
	}
	unlock(a);
	return true;
}

void hrc7000_air_close(hrc7000_air_t *a, bool chip)
{
	lock(a);
	if (a->open) {
		handoff_cancel(a);	// first: a completion that comes later finds nothing
		if (a->tx != HRC7000_AIR_RX) {
			bool mod = a->mod_saved;
			tx_stop(a, now(a), false, false);	// its TX_DONE goes nowhere: the session ends
			if (chip) {
				w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
				if (mod) {
					w(a, C7_RF_MOD_BIAS, a->mod_bias);
					hrc7000_air_tx_pre_on(a->dev, false, true);
				}
			}
		}
		if (chip && !a->suspended) {
			copy_off(a);
		} else {
			a->copy = false;
			restore(a, false);
		}
		a->open = false;
		a->cb = NULL;
		a->ev_tail = a->ev_head;
	}
	unlock(a);
}

void hrc7000_air_rx_restart(hrc7000_air_t *a)
{
	lock(a);
	if (a->open && a->copy) {
		a->tail = a->head;	// what the ring holds is from the old channel
		a->gap = true;
	}
	unlock(a);
}

void hrc7000_air_suspend(hrc7000_air_t *a)
{
	lock(a);
	if (a->open || a->tap) {
		handoff_cancel(a);	// the chip leaves DMR: the board's own mode change owns the RF now; resume asks again
		if (a->tx != HRC7000_AIR_RX) {
			bool mod = a->mod_saved;
			tx_stop(a, now(a), false, false);
			if (mod) {
				hrc7000_air_tx_pre_on(a->dev, false, true);	// the slot engine's transmissions need the board's
			}
		}
		a->copy = false;	// the saved registers stay: they are put back at the end
		a->suspended = true;
	}
	unlock(a);
	notify(a);
}

void hrc7000_air_resume(hrc7000_air_t *a)
{
	lock(a);
	if ((a->open || a->tap) && a->suspended) {
		a->suspended = false;
		if (a->tap || (a->fit & AIR_FIT_RX) != 0) {
			copy_start(a);	// not before the RF-off of a transmission cut short by the suspend is confirmed
		}
	}
	unlock(a);
}

// Samples the interrupt put in the ring, through the soft modem, a copy half at a time (each has its own time stamp
// and gap flag). Head, tail and a restart all move by whole halves, so each pass is one
static void rx_samples(hrc7000_air_t *a)
{
	for (;;) {
		uint32_t h = a->head, t = a->tail;
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		if (t == h || !a->open) {
			return;
		}
		if (a->gap_half[(t / HALF) % 2u]) {
			air_softmodem_rx_reset(a->sm);	// lost samples or a new set-up before this one: timing starts over
		}
		uint32_t t0 = now(a);
		air_softmodem_rx(a->sm, &a->buf->ring[t % HRC7000_AIR_RING], HALF, sample_time(a, t));
		a->st.modem_us += now(a) - t0;
		a->st.modem_span_us += HALF * SAMPLE_US;
		__atomic_thread_fence(__ATOMIC_RELEASE);
		a->tail = t + HALF;
	}
}

// The board's RF task reports the RF-off of the transmission token named done and the RF chip in receive (task level,
// the RF task). The receive filter, then the copy. TX_DONE is not part of this: tx_stop pushed it before the receive
// handoff opened, so the core's PA cutoff never waits for the RF task. A stale, repeated or cancelled token does nothing
void hrc7000_air_rf_released(hrc7000_air_t *a, uint32_t token)
{
	lock(a);
	bool go = token != 0 && a->handoff == token && a->copy_wait && (a->open || a->tap) && a->tx == HRC7000_AIR_RX &&
		  !a->suspended && a->restoring == 0;
	if (go) {
		a->restoring = token;
	}
	unlock(a);
	if (!go) {
		return;
	}
	if (a->ops->rx_restore != NULL) {
		a->ops->rx_restore(a->ops->ctx);
	}
	lock(a);
	if (a->handoff == token && a->copy_wait && (a->open || a->tap) && a->tx == HRC7000_AIR_RX && !a->suspended) {
		copy_on(a);	// clears copy_wait
		a->handoff = 0;
	}
	if (a->restoring == token) {
		a->restoring = 0;
	}
	unlock(a);
	notify(a);
}

void hrc7000_air_poll(hrc7000_air_t *a)
{
	lock(a);
	// The copy waits for the RF-off, never for a time: a transmission's RF may still be keyed. The board is only
	// nudged (its RF task looks again, and re-delivers a completion it already has); the chip is never touched here
	if (a->copy_wait && (a->open || a->tap) && a->tx == HRC7000_AIR_RX && (uint32_t)(now(a) - a->t_wait) > AIR_RX_BACK_US) {
		a->t_wait = now(a);
		a->st.rf_off_kicks++;
		if (a->ops->rf_kick != NULL) {
			a->ops->rf_kick(a->ops->ctx);
		}
	}
	if (a->open && on_air(a)) {
		uint32_t t = now(a);
		uint32_t last = a->tick_any ? a->t_tick : a->t_begin;
#if HRC7000_AIR_PCM
		if (a->pcm_on) {
			// No sample clock (its request lost, or the halves not in turn before the key)
			if (a->pa ? t - last > PCM_STALL_US : t - a->t_begin > PCM_NO_KEY_US) {
				tx_stop(a, t, true, true);
			} else {
				pcm_fill(a);
			}
		} else
#endif
		if ((uint32_t)(t - last) > STALL_US || (!a->pa && (uint32_t)(t - a->t_begin) > NO_KEY_US)) {
			tx_stop(a, t, true, true);	// no slot clock or no RF TX interrupt: never leave the PA up without them
		}
	}
	// A copy request lost for good (modem-hrc7000.md 3.3): a request line still high after the interrupt took the
	// request never interrupts again, and receive goes deaf. No half for 200 ms: the request cleared, the copy set up
	// again. The halted slot engine's own check (dmr.modem_stuck) does not run in a session
	if ((a->open || a->tap) && a->copy && a->tx == HRC7000_AIR_RX && !a->suspended &&
	    (uint32_t)(now(a) - a->t_copy) > AIR_COPY_STALL_US) {
		a->st.copy_restarts++;
		w(a, C7_SYS_INTERP_CLEAR, r(a, C7_SYS_INTERP_LIST));
		copy_on(a);
	}
	unlock(a);
	if (a->open && !a->tap && (a->fit & AIR_FIT_RX) != 0) {
		rx_samples(a);
	}
	while (a->open && a->ev_tail != a->ev_head) {
		__atomic_thread_fence(__ATOMIC_ACQUIRE);
		hrc7000_air_ev_t e = a->evq[a->ev_tail % HRC7000_AIR_EVQ];
		a->ev_tail++;
		if (e.kind == AIR_EV_TX_DONE) {
			a->ended = false;	// the core knows: what it queues from here is the next over's
		}
		air_event_t ev = { .kind = e.kind, .t_us = e.t_us, .arg = e.arg, .chunk = NULL };
		air_event_cb_t cb = a->cb;
		if (cb != NULL) {
			cb(&ev, a->cb_ctx);
		}
	}
}

uint32_t hrc7000_air_session(const hrc7000_air_t *a)
{
	return a->session;
}

bool hrc7000_air_tx_begin(hrc7000_air_t *a)
{
	return hrc7000_air_tx_begin_in(a, a->session, true);
}

bool hrc7000_air_tx_begin_in(hrc7000_air_t *a, uint32_t session, bool may)
{
	lock(a);
	bool mine = session == a->session;
	// Not while the last transmission's RF-off, receive filter and copy are still to come (a->copy_wait)
	bool ok = may && mine && a->open && a->tx == HRC7000_AIR_RX && !a->suspended && !a->copy_wait &&
		  (a->fit & AIR_FIT_TX) != 0 && txq_count(a) > 0;

#if HRC7000_AIR_PCM
	if (ok && pcm_begin(a)) {
		unlock(a);
		return true;
	}
#endif
	if (ok) {
		a->copy = false;	// the chip leaves FM: no copy halves while it sends
		// The modulation bytes the board wrote at hal_radio_t.tx() for this channel, scaled to the profile; back after
		a->mod_bias = r(a, C7_RF_MOD_BIAS);
		a->mod_saved = true;
		w(a, C7_RF_MOD_BIAS, hrc7000_air_mod_bias(a->p, a->mod_bias));
		// The chip's own TX data advance: with a board's larger one (for its DMR bursts) the RF TX interrupt came for
		// the session's first transmission only, and every later one ended unkeyed (modem-hrc7000.md 10.2)
		hrc7000_air_tx_pre_on(a->dev, true, true);
		w(a, C7_LAYER2_TXRX_CTRL, TXRX_NONE);
		w(a, C7_LAYER2_SLOTON, 0);
		w(a, C7_WORK_MODE, C7_WORK_MODE_FM);	// through FM: resets the state machine
		w(a, C7_WORK_MODE, WORK_MODE_PHY);
		// Idle in both halves until the first chunk's slot, so an early key sends idle. Half 0 first
		a->half = 0;
		fill_half(a, NULL, false);
		fill_half(a, NULL, false);
		a->last_due = false;
		a->lead = HRC7000_AIR_TX_LEAD_SLOTS;
		w(a, C7_LAYER2_CONTROL, L2_PHY_TX_MASTER);	// own timing: the first boundary comes within a slot
		w(a, C7_AUDIO_BUFFER_CLR, 0x03);
		a->t_begin = now(a);
		a->tick_any = false;
		a->underrun = false;
		a->pa = false;
		a->tx = HRC7000_AIR_START;
	} else if (mine && a->open && a->tx == HRC7000_AIR_RX) {
		// Refused, for whatever reason: what was queued for it goes (from RadioFoundry #1907). Not another session's,
		// nor a running transmission's
		txq_drop(a);
	}
	unlock(a);
	return ok;
}

bool hrc7000_air_tx_queue(hrc7000_air_t *a, const air_tx_chunk_t *c)
{
	lock(a);
	bool ok = a->open && !a->ended && (a->tx == HRC7000_AIR_RX || a->tx == HRC7000_AIR_START || a->tx == HRC7000_AIR_RUN)
		  && !a->end_req && !last_queued(a) && c->nsyms > 0 && c->nsyms <= HRC7000_AIR_SYMS
		  && txq_count(a) < HRC7000_AIR_TXQ;

	if (ok) {
		a->buf->txq[a->txq_head % HRC7000_AIR_TXQ] = *c;
		__atomic_thread_fence(__ATOMIC_RELEASE);
		a->txq_head++;
	}
	unlock(a);
	return ok;
}

uint8_t hrc7000_air_tx_space(const hrc7000_air_t *a)
{
	if (!a->open || a->ended || a->end_req || last_queued(a) || a->tx >= HRC7000_AIR_LAST) {
		return 0;
	}
	return (uint8_t)(HRC7000_AIR_TXQ - txq_count(a));
}

void hrc7000_air_tx_end(hrc7000_air_t *a)
{
	lock(a);
	if (a->open) {
		if (txq_count(a) > 0) {
			a->buf->txq[(uint8_t)(a->txq_head - 1u) % HRC7000_AIR_TXQ].flags |= AIR_TX_LAST;
		} else if (a->tx == HRC7000_AIR_START || a->tx == HRC7000_AIR_RUN) {
			a->end_req = true;
		}
	}
	unlock(a);
}

void hrc7000_air_tx_abort(hrc7000_air_t *a)
{
	lock(a);
	if (a->open) {
		if (a->tx != HRC7000_AIR_RX) {
			tx_stop(a, now(a), true, false);	// nothing if its end is running
		} else {
			txq_drop(a);	// never started: no TX_DONE
		}
	}
	unlock(a);
	notify(a);
}

bool hrc7000_air_tx_active(const hrc7000_air_t *a)
{
	return a->open && a->tx != HRC7000_AIR_RX;
}

#endif	// CONFIG_AIR
