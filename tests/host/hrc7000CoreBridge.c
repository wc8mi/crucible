// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The platform model (production RF task, glue and provider over fakes, hrc7000PlatModel.h)
// behind a small C API, so the production radio core (radio_sm.c, in radioCoreTest.c's fixture) can drive it.
#define PLAT_BRIDGE 1
#include "hrc7000PlatModel.h"

// ---- invariants, counted ----
unsigned plat_v[8];	// 0 copy on keyed RF, 1 copy before filter, 2 filter write while keyed, 3 board entry on a busy RF, 4 board entry while copy waits, 5 pending false while in flight
const char *plat_vname[8] = { "V1 copy runs while the RF chip is keyed", "V2 copy starts before the session's filter",
	"V3 filter written while keyed", "E1 board TX entry while the RF is keyed or in flight",
	"E2 board TX entry while the copy waits for the RF-off", "V4 pending() false while keyed or in flight", "", "" };
static bool copy_prev;
static void instant_checks(void)
{
	bool c = AIR->copy;
	bool scope = sess_p25 || TAP;
	if (c && !copy_prev && scope) {
		if (tx_pin) {
			plat_v[0]++;
		}
		if (reg43 != want_d()) {
			plat_v[1]++;
		}
	}
	if (c && tx_pin && copy_prev && scope) {
		plat_v[0]++;
	}
	copy_prev = c;
	if (bad_write_keyed) {
		plat_v[2]++;
		bad_write_keyed = 0;
	}
#ifdef VARIANT_HANDOFF
	if ((tx_pin || rf_busy) && !hrc_rfburst_pending()) {
		plat_v[5]++;
	}
#endif
}
static void note(int v) { (void)v; }

// ---- the wrapper provider: what the core calls ----
static hal_air_t wrap;
static bool w_open(const air_profile_t *p, void (*cb)(const air_event_t *, void *), void *ctx)
{
	bool ok = hrc_air.open(p, cb, ctx);
	if (ok) {
		sess_p25 = p != NULL && p->shape == AIR_SHAPE_C4FM && p->sym_rate == 4800;
	}
	instant_checks();
	return ok;
}
static void w_close(void) { hrc_air.close(); sess_p25 = false; instant_checks(); }
static bool w_begin(void)
{
	bool ok = hrc_air.tx_begin();
	if (ok) {
		isr(IRQ_MODEM_RF_TX);
	}
	instant_checks();
	return ok;
}
const hal_air_t *plat_air(void) { return &wrap; }
bool plat_have_ready(void)
{
#ifdef VARIANT_HANDOFF
	return true;
#else
	return false;
#endif
}

void plat_reset(void)
{
	profiles();
	build_ops();
	fresh();
	wrap = hrc_air;
	wrap.open = w_open;
	wrap.close = w_close;
	wrap.tx_begin = w_begin;
	immediate = true;
	memset(plat_v, 0, sizeof plat_v);
	copy_prev = false;
	in_isr = false;
}
void plat_set_immediate(bool v) { immediate = v; }
void plat_set_wedged(bool v) { wedged = v; if (!v) { step(); } }
bool plat_wedged(void) { return wedged; }
void plat_inject(void (*fn)(void)) { wait_hook = fn; }
bool plat_inject_pending(void) { return wait_hook != NULL; }

// the board
bool plat_tx_entry(void)
{
	bool busy = tx_pin || rf_tx || rf_busy;
#ifdef VARIANT_HANDOFF
	busy = busy || hrc_rfburst_pending();
#endif
	if (busy) {
		plat_v[3]++;
	}
#ifdef VARIANT_HANDOFF
	if (air_on && AIR->copy_wait) {
		plat_v[4]++;
	}
#endif
	board_tx_entry();
	instant_checks();
	return busy;
}
void plat_tx_off(void) { core_tx_off(); instant_checks(); }
void plat_rx(void) { if (!mode_away) board_retune(); instant_checks(); }
void plat_set_mode(bool digital)
{
	if (digital) {
		op_resume();
	} else {
		op_suspend();
	}
	instant_checks();
}
bool plat_pa_cut(void) { return pa_cut; }
void plat_clear_pa(void) { pa_cut = false; }
bool plat_keyed(void) { return tx_pin; }
bool plat_b_tx(void) { return b_tx; }
bool plat_rf_busy(void) { return rf_busy || rf_tx; }
bool plat_copy(void) { return air_on && AIR->copy; }
bool plat_tap_raw(void)
{
	bool ok = !mode_away && hrc_tap_start();
	if (ok) {
		tap_on = true;
	}
	instant_checks();
	return ok;
}
void plat_tap_stop(void) { op_tap_stop(); instant_checks(); }
bool plat_tap_on(void) { return tap_on; }
uint16_t plat_reg43(void) { return reg43; }
bool plat_ready(void)
{
#ifdef VARIANT_HANDOFF
	return wrap.tx_ready != NULL ? wrap.tx_ready() : true;	// whatever the session: the RF task's, not a session's
#else
	return true;
#endif
}
unsigned plat_on_calls(void) { return on_calls; }

// time: the core's ms, 5 ms per step
void plat_ms(uint32_t now_ms, bool slot_edge)
{
	uint32_t want = now_ms * 1000u + 1000000u;
	if (want > clock_us) {
		clock_us = want;
	}
	if (slot_edge && air_on && AIR->open && AIR->tx != HRC7000_AIR_RX) {
		isr(IRQ_MODEM_TS_TX);
	}
	if (air_on || tap_on) {
		hrc7000_air_poll(AIR);
	}
	step();
	instant_checks();
}
