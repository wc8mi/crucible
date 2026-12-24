// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The radio core's task: a request queue in front of the state machine (radio_sm.c), a status poll every
// RADIO_POLL_MS, the DMR call stack every RADIO_TICK_MS, and a snapshot of the view that other tasks copy under a
// mutex. It also implements the hotspot's radio operations (hotspot_radio_ops_t): they post requests and never wait,
// so the host link's MMDVM replies stay fast (docs/testing/mmdvm-audit.md A-15).
#include <string.h>
#include "radio/radio.h"
#include "radio/radio_deadline.h"
#include "radio/radio_sm.h"
#include "board.h"
#include "radio/radio_trunk.h"
#include "hal_time.h"
#include "config.h"
#if CONFIG_P25_PARROT
#include "p25/p25_parrot.h"
#endif
#if CONFIG_HOTSPOT
#include "hotspot/hotspot.h"
#include "radio/radio_hotspot.h"
#endif
#if CONFIG_DMR
#include "dmr/call/dmr_call.h"
#endif
#if CONFIG_DMR_DATA_CORE
#include "dmr/dmrDataService.h"
#endif
#if CONFIG_DMR_EMERGENCY
#include "dmr/dmr_emergency.h"
#endif
#if CONFIG_APRS
#include "aprs/aprs.h"
#endif
#if CONFIG_POSITION
#include "position/position.h"
#endif
#if CONFIG_SATELLITE_TLE
#include "satellite/service.h"
#endif
#if CONFIG_CLOCK
#include "board.h"
#include "clock/clock.h"
#endif
#if CONFIG_VOICE_PROMPTS
#include "voice/voice_play.h"
#endif
#if CONFIG_ZONE_WRITE
#include "codeplug/zone_edit.h"
#endif
#if CONFIG_BEEP
#include "radio/beep.h"
#endif
#if CONFIG_AIR_RAW
#include "debuglink/debuglink_air.h"
#endif
#include "FreeRTOS.h"
#include "task.h"
#include "queue.h"
#include "semphr.h"

// Task layout (see core/app/app.c for the whole picture)
#define RADIO_TASK_PRIORITY	4
// A board whose deepest radio task chain needs more (tools/stack_check.py) passes its own RADIO_TASK_STACK
#ifndef RADIO_TASK_STACK
// words: the DMR call stack and the AMBE FEC run here (RADIO_TASK_STACK_DMR). A platform whose compiler builds deeper
// frames (link-time inlining) sets its own (platform.mk)
#ifndef RADIO_TASK_STACK_DMR
// words: GCC 15.2 ARM stack-check; the deepest shared STM32F4 DMR chain (scan, dual tune, then P25 or RF set-up)
// needed 184 B more than 776, so 822. Board overrides stay in board.mk or platform.mk
#define RADIO_TASK_STACK_DMR	822
#endif
#if CONFIG_DMR
#define RADIO_TASK_STACK	RADIO_TASK_STACK_DMR
#else
#ifndef RADIO_TASK_STACK_FM
// words: GCC 15.2 ARM; FM-only with Quick Watch needed 376 B more than 592 (make stack-check), so 686
#define RADIO_TASK_STACK_FM	686
#endif
#define RADIO_TASK_STACK	RADIO_TASK_STACK_FM
#endif
#endif
#define RADIO_QUEUE_LEN		16

static radio_sm_t sm RFOUNDRY_CPU_RAM;	// owned by the radio task; CPU only
static radio_settings_t pending_settings;	// radio_set_settings -> the radio task, under view_lock
static radio_settings_t shared_settings;	// the published copy, under view_lock
// Settings generations, under view_lock: radio_set_settings counts sent, the radio task notes the one it copied
// (taken) and publish() the one shared_settings now holds (published). While published lags sent, the last sent
// settings are the ones in force soon, so radio_get_settings answers with them. While taken lags sent, the radio task
// has settings to take in: it looks on every pass, so a full request queue can't lose them
static uint32_t settings_sent, settings_taken, settings_published;
// Their place among the requests, which is the order the queue let them in: how many requests that were in the queue as
// radio_set_settings ran are still there. The radio task takes a request out and counts it here in one step under
// view_lock (take_request), so the number always fits the queue. A sender paused before the queue or waiting for room
// has no place yet: its request comes after the settings. Further settings sent before the task takes them in keep the
// place of the first
static uint8_t settings_behind;
// TX inhibit, under view_lock. Turning it on blocks the transmitter at once (radio_sm_tx_block), before the settings are
// taken in. Turning it off keeps the block until every request that was in the queue at that moment is done, counted in
// tx_behind and not in settings_behind, which can be an earlier edit's place. The block then goes in the step that takes
// the next request, if the settings sent last still allow transmitting; requests that keep coming don't hold it back
static bool tx_block, tx_lift;		// blocked; ... and waiting for tx_behind to come off
static uint8_t tx_behind;
// Which presses were made while it was blocked. radio_press_mark is 0 under the block or the inhibit and another number
// after each (tx_marks, the last one used): whoever sees a press reads it then, and a press whose mark is no longer the
// current one is refused, whether it was held up before the queue, repeated or late. It doesn't wrap: out of numbers, it
// stays 0. In the queue a press carries the 8-bit tx_epoch instead, RADIO_PRESS_REFUSED when it came too late, and each
// new block starts another epoch. That doesn't wrap either: it stays at RADIO_PRESS_REFUSED, where every press is refused,
// until no press is on its way (tx_presses), and only then starts again
static uint32_t tx_marks = 1;
static bool tx_stopped;			// a block began that radio_sm_tx_blocked has not been told of
static uint8_t tx_epoch = 1;
static uint8_t tx_presses;		// presses stamped and not taken out yet: at most the queue and one for each task
// The press each source holds: the mark of its first DOWN since the last UP. A DOWN sent again is the same press, even
// if the queue had no room for the first one
#define PRESS_NONE	0u
#define PRESS_STALE	UINT32_MAX	// its first DOWN was made under a block; never a mark
static uint32_t press_held[RADIO_PRESS_SOURCES];
static radio_view_t shared_view;	// the published copy, under view_lock
#if CONFIG_AIR
static radio_vfo_memory_t selected_vfo_memory;
static uint32_t selected_vfo_target;
#endif
#if CONFIG_SATELLITE_TLE
static radio_satellite_view_t shared_satellite_view;
// A static for now, not pvPortMalloc: the RTOS heap holds every task stack and, where it is only the CPU RAM the statics
// leave, has no room for this. Zeroed at start-up like any .bss
static satellite_service_t satellite_service_state;
static satellite_service_t *const satellite_service = &satellite_service_state;
static SemaphoreHandle_t satellite_lock;
#endif
#if CONFIG_YSF
static struct { uint8_t cmd; uint32_t arg; char text[YSF_WX_TEXT_LEN + 1]; } pending_wx;	// radio_req_ysf_wx
#endif
#if CONFIG_AIR_RAW
static volatile bool bench_held, bench_keyed;	// published sm.air_bench, sm.bench_keyed
static volatile uint8_t bench_ack;		// published sm.bench_seq
static uint8_t bench_seq;			// the debug link task's
static const debuglink_air_core_t bench_core;	// below
#endif
#if CONFIG_DMR_TRUNK
static radio_t3_view_t shared_t3;	// ... and the whole trunking view (radio_get_t3_view)
#endif
#if CONFIG_DMR_ROAMING
static radio_roam_detail_t shared_roamd;	// ... and roaming's detail (radio_with_roam_detail)
#endif
static volatile uint8_t keys_on_air;	// radio_sm_keys_on_air, read without the lock (radio_press_on_air)
static volatile bool dtmf_ready;	// shared_view.dtmf_ready, read without the lock (radio_dtmf_ready)
#if CONFIG_DUAL_WATCH
static channel_t shared_vfo[2];		// the VFOs' settings (radio_get_vfo), under view_lock
static bool shared_vfo_ok[2];
#endif
#if CONFIG_SCAN
static radio_dual_ref_t shared_dual[2];	// dual watch (radio_get_dual), under view_lock
static uint8_t shared_dual_sel, shared_dual_at;
static bool shared_dual_on;
#endif
#if CONFIG_QUICK_WATCH
static quickwatch_t shared_quickwatch;	// pin list (radio_get_quickwatch), under view_lock
#endif
#if CONFIG_BATTERY_GRAPH
static batt_hist_view_t shared_batt_hist RFOUNDRY_COLD_RAM;	// session battery history (radio_get_batt_history)
#endif
static volatile uint32_t shared_serial;
static volatile bool power_off_busy;	// radio_req_power_off until the radio core is done
static volatile bool power_off_wanted;	// published view.power_off
static SemaphoreHandle_t view_lock;
static QueueHandle_t requests;
#if CONFIG_MIC_TEST
static volatile uint8_t mic_test_request_state;	// MIC_TEST_*: the UI's view of the tester's request
static volatile bool mic_test_close_pending;	// a close the full queue refused: sent on the next turn
#endif
#if CONFIG_P25_PARROT
static volatile uint8_t parrot_request_state;
static volatile bool parrot_close_pending;
#endif

static volatile uint32_t req_handled, req_dropped;

// Every press stamped and not handled yet is refused from now on. Under view_lock
static void void_presses(void)
{
	if (tx_presses != 0 && tx_epoch < RADIO_PRESS_REFUSED) {
		tx_epoch++;
	}
}

// After tx_block or shared_settings changed, under view_lock. Only the radio task ever gives out a new mark, so a check
// made there can't be overtaken by a lift
static void mark_tx(void)
{
	bool off = tx_block || shared_settings.tx_inhibit;
	bool was_off = radio_press_mark() == 0;
	if (off && !was_off) {
		void_presses();
		radio_sm_press_mark(0);
		tx_stopped = true;
	} else if (!off && was_off && tx_marks < PRESS_STALE - 1u) {
		radio_sm_press_mark(++tx_marks);
	}
}

// Under view_lock
static void block_tx(bool on)
{
	tx_block = on;
	radio_sm_tx_block(on);
	mark_tx();
}

// A request that starts a transmission for the user or a host. Never a release: it always counts
static bool is_press(const radio_req_t *req)
{
	switch (req->type) {
	case RREQ_PTT:
	case RREQ_TONE_BURST:
	case RREQ_TONE_BURST_KEY:
	case RREQ_AIR_TX:
		return req->arg != 0;
	case RREQ_YSF_WX:
	case RREQ_HS_CWID:
#if CONFIG_SATELLITE_TLE
	case RREQ_SATELLITE_ARM:
#endif
		return true;
	default:
		return false;
	}
}

static bool post_request(const radio_req_t *req, TickType_t wait)
{
	if (xQueueSend(requests, req, wait) != pdTRUE) {
		req_dropped++;	// the queue was full: the request is lost
		return false;
	}
	return true;
}

// A press made when the mark was `mark`. Out of line, so that the copy is not in every sender's frame
static bool __attribute__((noinline)) send_press(const radio_req_t *req, TickType_t wait, uint32_t mark)
{
	radio_req_t r = *req;
	xSemaphoreTake(view_lock, portMAX_DELAY);
	if (tx_presses == 0) {
		tx_epoch = 1;
	}
	tx_presses++;
	r.press = mark != 0 && mark == radio_press_mark() ? tx_epoch : RADIO_PRESS_REFUSED;
	xSemaphoreGive(view_lock);
	if (post_request(&r, wait)) {
		return true;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	tx_presses--;
	xSemaphoreGive(view_lock);
	return false;
}

static bool send(const radio_req_t *req, TickType_t wait)
{
	uint32_t mark = radio_press_mark();	// before anything that can wait
	return is_press(req) ? send_press(req, wait, mark) : post_request(req, wait);
}

// The mark `source`'s press counts with (press_held)
static uint32_t press_mark_held(radio_press_source_t source, bool down, uint32_t mark)
{
	xSemaphoreTake(view_lock, portMAX_DELAY);
	if (!down) {
		press_held[source] = PRESS_NONE;
	} else if (press_held[source] == PRESS_NONE) {
		press_held[source] = mark != 0 ? mark : PRESS_STALE;
	}
	mark = press_held[source];
	xSemaphoreGive(view_lock);
	return mark;
}

// Edges must not be lost (a lost release would keep transmitting until the time-out)
static bool send_edge(const radio_req_t *req, radio_press_source_t source, uint32_t mark)
{
	if (requests == NULL) {
		return false;
	}
	mark = press_mark_held(source, req->arg != 0, mark);
	return is_press(req) ? send_press(req, pdMS_TO_TICKS(50), mark) : post_request(req, pdMS_TO_TICKS(50));
}

#if CONFIG_DMR
// The DMR stack's wake (dmr_call_set_wake): the end of a transmission is acted on at once, not at the next tick up to
// RADIO_TICK_MS later, so the receiver is back for a reply 30 ms after the last burst. One in the queue at a time.
// Only the modem's event callback posts it, from one task, so the flag needs no atomics
static volatile bool wake_posted;

static void wake(void)
{
	if (!wake_posted) {
		wake_posted = true;
		radio_req_t req = { .type = RREQ_WAKE };
		if (xQueueSend(requests, &req, 0) != pdTRUE) {
			wake_posted = false;	// the queue was full: the tick comes anyway
		}
	}
}
#endif

#if CONFIG_HOTSPOT
// radio_hotspot.c's way into the queue: from the host link task, never waiting except for a request that must not be
// lost (the leave: the channel comes back with it)
static bool hs_post(const radio_req_t *req, bool must)
{
	TickType_t wait = must ? pdMS_TO_TICKS(50) : 0;
	if (requests == NULL) {
		return false;
	}
	// The host's CW ID brings the mark from when the host asked for it (hs_cw_id)
	return req->type == RREQ_HS_CWID ? send_press(req, wait, req->arg2) : send(req, wait);
}
#endif

static uint32_t published_serial = UINT32_MAX;	// sm.serial at the last publish
static uint32_t published_reqs;				// req_handled at the last publish

static void publish(void)
{
#if CONFIG_SATELLITE_TLE
	satellite_service_live_view_t satellite_live;
	satellite_service_live_view(satellite_service, &satellite_live);
#endif
	xSemaphoreTake(view_lock, portMAX_DELAY);
#if CONFIG_DMR_TRUNK
	radio_sm_t3_brief(&sm);
	shared_t3 = radio_t3v;
#endif
#if CONFIG_DMR_ROAMING
	shared_roamd = radio_roamd;
#endif
	shared_view = sm.view;
#if CONFIG_AIR
	selected_vfo_target = radio_sm_selected_vfo_memory(&sm, &selected_vfo_memory);
#endif
#if CONFIG_SATELLITE_TLE
	shared_satellite_view.tracking = sm.satellite_view;
	shared_satellite_view.valid = sm.satellite_view.tracking && satellite_live.pass_valid;
	shared_satellite_view.visible_now = shared_satellite_view.valid && satellite_live.pass_visible_now;
	shared_satellite_view.los_known = shared_satellite_view.valid && satellite_live.pass_los_known;
	shared_satellite_view.horizon_clipped =
		shared_satellite_view.valid && satellite_live.pass_horizon_clipped;
	shared_satellite_view.aos_in_s = satellite_live.aos_in_s;
	shared_satellite_view.los_in_s = satellite_live.los_in_s;
	shared_satellite_view.maximum_elevation_tenths = satellite_live.maximum_elevation_tenths;
	shared_satellite_view.elevation_tenths = satellite_live.elevation_tenths;
#endif
	dtmf_ready = sm.view.dtmf_ready;
	keys_on_air = radio_sm_keys_on_air(&sm);
	radio_sm_shown_view(&sm, &shared_view);	// a roaming survey visit: the screens keep the site it left
	shared_serial = sm.serial;
	shared_settings = sm.set;
	mark_tx();	// a reload can turn the inhibit on too: no press from before it keys once it is off again
	settings_published = settings_taken;
	if (tx_block && !tx_lift && settings_taken == settings_sent) {
		block_tx(false);	// the settings in force inhibit by themselves
	}
#if CONFIG_DUAL_WATCH
	shared_vfo[sm.vfo_idx & 1u] = sm.vfo_ch;
	shared_vfo_ok[sm.vfo_idx & 1u] = sm.vfo_seeded;
	shared_vfo[!sm.vfo_idx] = sm.vfo_other.ch;
	shared_vfo_ok[!sm.vfo_idx] = sm.vfo_other.seeded;
#endif
#if CONFIG_SCAN
	shared_dual_on = sm.scan.kind == SCAN_DUAL;
	shared_dual[0] = sm.dual[0];
	shared_dual[1] = sm.dual[1];
	shared_dual_sel = sm.dual_sel;
	shared_dual_at = sm.dual_at;
#endif
#if CONFIG_QUICK_WATCH
	// Not under DUAL_WATCH or the dual-ref SCAN publish: QW stays on when Dual watch is off
	shared_quickwatch = sm.quickwatch;
#endif
#if CONFIG_BATTERY_GRAPH
	if (sm.batt.hist.count != shared_batt_hist.count || sm.batt.hist.last_ms != shared_batt_hist.last_ms) {
		batt_hist_snapshot(&sm.batt.hist, &shared_batt_hist);
	}
#endif
	xSemaphoreGive(view_lock);
	power_off_wanted = sm.view.power_off;
	if (sm.power_off_req) {
		power_off_busy = sm.power_off_busy;
	}
#if CONFIG_HOTSPOT
	radio_hs_publish(&sm);
#endif
#if CONFIG_AIR_RAW
	bench_held = sm.air_bench;
	bench_keyed = sm.bench_keyed;
	bench_ack = sm.bench_seq;
#endif
}

// Takes the next request out of the queue, if there is one, and first takes in the pending settings when it is their
// turn: every request that was in the queue before them is done. Returns whether it took them in. The lock covers only
// the queue and the copy, nothing that waits. Out of line, so that `set` is not in radio_task's frame (see loop_wait)
static bool __attribute__((noinline)) take_request(radio_req_t *req, bool *got)
{
	radio_settings_t set;
	bool turn = false, unblocked = false;
	xSemaphoreTake(view_lock, portMAX_DELAY);
	bool stopped = tx_stopped;
	tx_stopped = false;
	*got = xQueueReceive(requests, req, 0) == pdTRUE;
	if (*got && req->press != 0) {
		tx_presses--;
		req->press = req->press == tx_epoch && tx_epoch != RADIO_PRESS_REFUSED ? 0 : RADIO_PRESS_REFUSED;
	}
	if (settings_taken != settings_sent) {
		if (*got && settings_behind > 0) {
			settings_behind--;
		} else {
			turn = true;
			set = pending_settings;
			settings_taken = settings_sent;
		}
	}
	if (tx_lift) {
		if (*got && tx_behind > 0) {
			tx_behind--;
		} else {
			// The settings that turned the inhibit off are in: their place was never behind this one
			tx_lift = false;
			if (!pending_settings.tx_inhibit) {
				block_tx(false);
				unblocked = true;
			}
		}
	}
	xSemaphoreGive(view_lock);
	if (stopped) {
		radio_sm_tx_blocked(&sm, hal_millis());	// even if the block is over by now
	}
	if (turn) {
		radio_sm_set_settings(&sm, &set, hal_millis());
	}
	if (unblocked) {
		radio_sm_tx_unblocked(&sm, hal_millis());
	}
	return turn || unblocked;
}

// The next request to handle; false when the queue is empty. Settings are published as soon as they are taken in:
// requests that keep coming must not hold back the copy either
static bool next_request(radio_req_t *req)
{
	bool got;
	if (take_request(req, &got)) {
		publish();
	}
	return got;
}

#if CONFIG_SATELLITE_TLE
static satellite_service_channel_t satellite_channel(void)
{
	return (satellite_service_channel_t){
		.vfo = sm.view.vfo,
		.vfo_index = sm.view.vfo_index,
		.zone_index = sm.view.zone_index,
		.zone_pos = sm.view.zone_pos,
		.channel_number = sm.view.channel_number,
		.hotspot = sm.view.hotspot,
		.scan = sm.view.scan,
	};
}

static void satellite_apply_update(const satellite_service_update_t *update, uint32_t now_ms)
{
	radio_sm_satellite_update(&sm, update->tracking, update->record_index, update->status,
				  update->nominal_rx_hz, update->nominal_tx_hz, update->tx_tone_tenths,
				  update->override_active, update->targets.rx_hz, update->targets.tx_hz,
				  update->targets.rx_offset_hz, update->targets.tx_offset_hz, now_ms);
}

static void satellite_request(bool enabled, uint8_t record_index, uint32_t now_ms)
{
	satellite_service_update_t update;
	// A scan stops and dual watch pauses first: the service refuses a channel a scan moves
	uint8_t notice = enabled ? radio_sm_satellite_prepare(&sm, now_ms) : RADIO_SAT_NOTICE_NONE;
	satellite_service_channel_t channel = satellite_channel();
	satellite_service_tracking_request(satellite_service, enabled, record_index, now_ms, &channel, &update);
	satellite_apply_update(&update, now_ms);
	if (enabled && !update.tracking)
		notice = RADIO_SAT_NOTICE_UNAVAILABLE;	// refused: the UI says so instead of showing Off alone
	if (notice != RADIO_SAT_NOTICE_NONE)
		radio_sm_satellite_notice(&sm, notice);
}

static void satellite_scan_request(bool enabled, uint32_t now_ms)
{
	satellite_service_update_t update;
	bool changed = satellite_service_scan_request(satellite_service, enabled, now_ms, &update);
	if (changed)
		satellite_apply_update(&update, now_ms);
}

static void satellite_run(uint32_t now_ms)
{
	satellite_service_channel_t channel = satellite_channel();
	satellite_service_update_t update;
	satellite_service_scan_step(satellite_service, now_ms);
	bool changed = satellite_service_tick(satellite_service, now_ms, &channel, &update);
	if (changed)
		satellite_apply_update(&update, now_ms);
}
#endif

static TickType_t next_watch;	// board.radio->rx_watch's next call

// Ticks the loop may wait from now for a request: until `due` (the next tick or poll), the board's receive watch or a
// beep's next tone change, whichever comes first. This and loop_run stay out of line: inlined, their locals added 40
// bytes to radio_task's frame, which is under every deep chain of the task (make stack-check)
static int32_t __attribute__((noinline)) loop_wait(TickType_t due)
{
	if (board.radio != NULL && board.radio->rx_watch != NULL && (int32_t)(next_watch - due) < 0) {
		due = next_watch;
	}
	int32_t left = (int32_t)(due - xTaskGetTickCount());
#if CONFIG_BEEP
	int32_t tone = beep_tone_wait(hal_millis());	// a beep's tone changes on time, not on the next poll
	if (tone >= 0 && (int32_t)pdMS_TO_TICKS((uint32_t)tone) < left) {
		left = (int32_t)pdMS_TO_TICKS((uint32_t)tone);
	}
#endif
	return left;
}

// After the requests: a beep's tone change, and the board's receive watch when due
static void __attribute__((noinline)) loop_run(TickType_t now, TickType_t tick_period)
{
#if CONFIG_BEEP
	beep_tone_run(hal_millis());
#endif
	if (board.radio != NULL && board.radio->rx_watch != NULL && (int32_t)(now - next_watch) >= 0) {
		uint8_t ms = board.radio->rx_watch();
		next_watch = now + (ms != 0 ? pdMS_TO_TICKS(ms) : tick_period);
	}
}

static void radio_task(void *arg)
{
	(void)arg;
#if CONFIG_CLOCK
	clock_init(hal_millis());
#endif
#if CONFIG_SATELLITE_TLE
	satellite_service_init(satellite_service);
#endif
	TickType_t period = pdMS_TO_TICKS(RADIO_POLL_MS);
	TickType_t tick_period = pdMS_TO_TICKS(RADIO_TICK_MS);
	TickType_t next_poll = xTaskGetTickCount() + period;
	TickType_t next_tick = xTaskGetTickCount() + tick_period;
	next_watch = next_tick;

	for (;;) {
		TickType_t due = (int32_t)(next_tick - next_poll) < 0 ? next_tick : next_poll;
		int32_t left = loop_wait(due);
		radio_req_t req;
		bool woken = false;
		// Only waits: next_request takes it out. With no request it still looks for settings, sent while the queue had
		// no room for RREQ_SETTINGS
		(void)xQueuePeek(requests, &req, left > 0 ? (TickType_t)left : 0);
		if (next_request(&req)) {
			do {
				req_handled++;
				if (req.type == RREQ_WAKE) {
#if CONFIG_DMR
					wake_posted = false;
#endif
					woken = true;
#if CONFIG_YSF
				} else if (req.type == RREQ_YSF_WX) {
					uint8_t wcmd;
					uint32_t warg;
					char text[YSF_WX_TEXT_LEN + 1];
					xSemaphoreTake(view_lock, portMAX_DELAY);
					wcmd = pending_wx.cmd;
					warg = pending_wx.arg;
					memcpy(text, pending_wx.text, sizeof text);
					xSemaphoreGive(view_lock);
					if (radio_ysf_wx_arm(wcmd, warg, text))
						radio_sm_request(&sm, &req, hal_millis());
#endif
				} else if (req.type == RREQ_SETTINGS) {
					// Only wakes the task: next_request has taken the settings in
				}
#if CONFIG_SATELLITE_TLE
				else if (req.type == RREQ_SATELLITE_TRACK) {
					satellite_request(req.arg != 0, (uint8_t)req.arg2, hal_millis());
				}
				else if (req.type == RREQ_SATELLITE_SCAN) {
					satellite_scan_request(req.arg != 0, hal_millis());
				}
#endif
				else {
#if CONFIG_SATELLITE_TLE && CONFIG_SCAN
					bool tracking = sm.satellite_view.tracking;
#endif
					radio_sm_request(&sm, &req, hal_millis());
#if CONFIG_SATELLITE_TLE && CONFIG_SCAN
					// The VFO scan has restored the channel. Stop its tracking service before the next request.
					if (tracking && !sm.satellite_view.tracking &&
					    (req.type == RREQ_SCAN || req.type == RREQ_SCAN_VFO)) {
						satellite_request(false, 0, hal_millis());
					}
#endif
#if CONFIG_MIC_TEST
					if (req.type == RREQ_MIC_TEST && req.arg == RADIO_MIC_TEST_OPEN &&
					    mic_test_request_state == MIC_TEST_OPENING)
						mic_test_request_state = sm.mic_test ? MIC_TEST_ON : MIC_TEST_REFUSED;
					else if (!sm.mic_test && (mic_test_request_state == MIC_TEST_ON ||
						 (req.type == RREQ_MIC_TEST && req.arg == RADIO_MIC_TEST_CLOSE)))
						mic_test_request_state = MIC_TEST_OFF;
#endif
#if CONFIG_P25_PARROT
					if (req.type == RREQ_P25_PARROT && req.arg == P25_PARROT_OPEN &&
					    parrot_request_state == P25_PARROT_OPENING)
						parrot_request_state = sm.p25_parrot ? P25_PARROT_READY : P25_PARROT_REFUSED;
					else if (!sm.p25_parrot && (parrot_request_state == P25_PARROT_READY ||
						 (req.type == RREQ_P25_PARROT && req.arg == P25_PARROT_CLOSE)))
						parrot_request_state = P25_PARROT_OFF;
#endif
				}
			} while (next_request(&req));
		}
#if CONFIG_MIC_TEST
		if (mic_test_close_pending) {
			const radio_req_t close = { .type = RREQ_MIC_TEST, .arg = RADIO_MIC_TEST_CLOSE };
			radio_sm_request(&sm, &close, hal_millis());
			mic_test_close_pending = false;
			mic_test_request_state = MIC_TEST_OFF;
		}
#endif
#if CONFIG_P25_PARROT
		if (parrot_close_pending) {
			const radio_req_t close = { .type = RREQ_P25_PARROT, .arg = P25_PARROT_CLOSE };
			radio_sm_request(&sm, &close, hal_millis());
			parrot_close_pending = false;
			parrot_request_state = P25_PARROT_OFF;
		}
#endif
		// Each deadline is set from the clock after its work, not before: a tick or poll that outlasts its period
		// (a scan's retune) must not make the next one due at once, or the lower priority tasks never run
		TickType_t now = xTaskGetTickCount();
		loop_run(now, tick_period);
		bool polled = false;
		if (woken || (int32_t)(now - next_tick) >= 0) {
			radio_sm_tick(&sm, hal_millis());
			now = xTaskGetTickCount();
			next_tick = radio_deadline_next(woken ? now : next_tick, tick_period, now);	// a wake's tick counts as the next one
		}
		#if CONFIG_CLOCK
		clock_tick(hal_millis());
		#endif
		#if CONFIG_SATELLITE_TLE
		satellite_run(hal_millis());
		#endif
		if ((int32_t)(now - next_poll) >= 0) {
			radio_sm_poll(&sm, hal_millis());
			polled = true;
#if CONFIG_HOTSPOT
			radio_hs_watch(&sm, hal_millis());
#endif
			next_poll = radio_deadline_next(next_poll, period, xTaskGetTickCount());
		}
		// The copy to the other tasks after a poll (the levels), a wake (a call event) or a change the state machine
		// counted: not with every tick, where 150 us of copying under the lock 120 times a second showed nothing new
		// Also after any request (a bench step, settings: their acks are in the copy) and on every pass in hotspot mode
		// (its carrier and slot state change with the tick)
		if (polled || woken || req_handled != published_reqs || sm.hotspot || sm.serial != published_serial) {
			published_reqs = req_handled;
			published_serial = sm.serial;
			publish();
		}
	}
}

#if CONFIG_DMR_DATA_CORE
// The data service's API (dmr_data_api.h) is called from the UI and debug link tasks: its copies are short (an inbox
// message), so the scheduler is held rather than a mutex taken (no priority games with the radio task)
static void data_lock(void) { vTaskSuspendAll(); }
static void data_unlock(void) { (void)xTaskResumeAll(); }
#endif

#if CONFIG_POSITION
// The position service's and the APRS engine's any-task calls (position.h, aprs.h): short copies, the same way
static void copy_lock(void) { vTaskSuspendAll(); }
static void copy_unlock(void) { (void)xTaskResumeAll(); }
#endif

#if CONFIG_SATELLITE_TLE
static void satellite_set_locked(bool locked)
{
	if (locked)
		xSemaphoreTake(satellite_lock, portMAX_DELAY);
	else
		xSemaphoreGive(satellite_lock);
}
#endif

void radio_core_start(void)
{
#if CONFIG_APRS
	aprs_set_lock(copy_lock, copy_unlock);
#endif
#if CONFIG_POSITION
	position_set_lock(copy_lock, copy_unlock);
#endif
#if CONFIG_CLOCK
	clock_set_lock(copy_lock, copy_unlock);
	if (board.system != NULL) {
		const clock_rtc_t rtc = { board.system->rtc_get, board.system->rtc_set };
		clock_set_rtc(&rtc);
	}
#endif
#if CONFIG_DMR_DATA_CORE
	dmrDataServiceSetLock(data_lock, data_unlock);
#endif
#if CONFIG_DMR_EMERGENCY
	dmr_emergency_set_lock(data_lock, data_unlock);	// the same short copies
#endif
	view_lock = xSemaphoreCreateMutex();
	requests = xQueueCreate(RADIO_QUEUE_LEN, sizeof(radio_req_t));
	configASSERT(view_lock != NULL && requests != NULL);
#if CONFIG_SATELLITE_TLE
	satellite_lock = xSemaphoreCreateMutex();
	configASSERT(satellite_lock != NULL);
	satellite_service_set_lock(satellite_set_locked);
#endif
#if CONFIG_ZONE_WRITE
	// A zone add or delete a power cut interrupted: the saved zone indexes match the zones before the radio core reads
	// them. Here, not in radio_sm_init: its frame isn't live under the settings save down to the flash driver
	zone_edit_settle();
#endif
	radio_sm_init(&sm, hal_millis());
#if CONFIG_VOICE_PROMPTS
	(void)voice_play_load(false);	// the pack's header only: its body was checked when it was written
#endif
#if CONFIG_DMR
	dmr_call_set_wake(wake);
	dmr_call_set_wake_listen(board.radio->dmr_wake_listen);
#endif
#if CONFIG_DMR_TRUNK
	radio_sm_t3_brief(&sm);
	shared_t3 = radio_t3v;
#endif
#if CONFIG_DMR_ROAMING
	shared_roamd = radio_roamd;
#endif
	shared_view = sm.view;
#if CONFIG_AIR
	selected_vfo_target = radio_sm_selected_vfo_memory(&sm, &selected_vfo_memory);
#endif
	shared_serial = sm.serial;
	shared_settings = sm.set;
	mark_tx();
#if CONFIG_HOTSPOT
	radio_hs_init(hs_post);
#endif
	xTaskCreate(radio_task, "radio", RADIO_TASK_STACK, NULL, RADIO_TASK_PRIORITY, NULL);
#if CONFIG_AIR_RAW
	debuglink_air_set_core(&bench_core);
#endif
#if CONFIG_HOTSPOT
	hotspot_set_radio(&radio_hs_ops);
#endif
}

#if CONFIG_AIR
uint32_t radio_get_selected_vfo_memory(uint8_t mode, radio_vfo_memory_t *out)
{
	if (view_lock == NULL)
		return 0;
	xSemaphoreTake(view_lock, portMAX_DELAY);
	uint32_t target = selected_vfo_memory.mode == mode + 1u ? selected_vfo_target : 0;
	if (target != 0 && out != NULL)
		*out = selected_vfo_memory;
	xSemaphoreGive(view_lock);
	return target;
}
#endif

void radio_get_view(radio_view_t *v)
{
	if (view_lock == NULL) {
		memset(v, 0, sizeof(*v));
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*v = shared_view;
	xSemaphoreGive(view_lock);
}

#if CONFIG_BATTERY_GRAPH
bool radio_get_batt_history(batt_hist_view_t *out)
{
	if (out == NULL) {
		return false;
	}
	if (view_lock == NULL) {
		memset(out, 0, sizeof(*out));
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*out = shared_batt_hist;
	xSemaphoreGive(view_lock);
	return out->count != 0u;
}
#endif

void radio_get_channel_profile(channel_t *ch)
{
	if (ch == NULL)
		return;
	if (view_lock == NULL) {
		memset(ch, 0, sizeof(*ch));
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*ch = shared_view.ch;
#if CONFIG_SATELLITE_TLE
	if (shared_satellite_view.tracking.tracking) {
		if (shared_satellite_view.tracking.nominal_rx_hz != 0u)
			ch->rx_hz = shared_satellite_view.tracking.nominal_rx_hz;
		if (shared_satellite_view.tracking.nominal_tx_hz != 0u)
			ch->tx_hz = shared_satellite_view.tracking.nominal_tx_hz;
	}
#endif
	xSemaphoreGive(view_lock);
}

#if CONFIG_SATELLITE_TLE
bool radio_get_satellite_path(satellite_path_view_t *path)
{
	if (path == NULL)
		return false;
	if (satellite_lock == NULL) {
		memset(path, 0, sizeof(*path));
		return false;
	}
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	satellite_service_path_view(satellite_service, path);
	xSemaphoreGive(satellite_lock);
	return true;
}

bool radio_get_satellite_view(radio_satellite_view_t *view)
{
	if (view == NULL)
		return false;
	if (view_lock == NULL) {
		memset(view, 0, sizeof(*view));
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*view = shared_satellite_view;
	xSemaphoreGive(view_lock);
	return true;
}

void radio_req_satellite_scan(bool enabled)
{
	if (requests == NULL)
		return;
	radio_req_t req = { .type = RREQ_SATELLITE_SCAN, .arg = enabled };
	send(&req, 0);
}

// The service's status goes to the UI as it is
_Static_assert((int)RADIO_SAT_SCAN_UNAVAILABLE == (int)SATELLITE_SERVICE_SCAN_UNAVAILABLE &&
	       (int)RADIO_SAT_SCAN_NO_POSITION == (int)SATELLITE_SERVICE_SCAN_NO_POSITION &&
	       (int)RADIO_SAT_SCAN_NO_TIME == (int)SATELLITE_SERVICE_SCAN_NO_TIME, "one scan status order");

void radio_get_satellite_scan(uint8_t *status, uint8_t *completed, uint8_t *total, uint8_t *passes)
{
	if (satellite_lock == NULL) {
		if (status != NULL) *status = RADIO_SAT_SCAN_IDLE;
		if (completed != NULL) *completed = 0u;
		if (total != NULL) *total = 0u;
		if (passes != NULL) *passes = 0u;
		return;
	}
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	satellite_service_scan_state(satellite_service, status, completed, total, NULL, NULL, NULL);
	if (passes != NULL)
		*passes = satellite_service_list_count(satellite_service, hal_millis());	// the list shown, as of now
	xSemaphoreGive(satellite_lock);
}

bool radio_get_satellite_pass(uint8_t rank, radio_satellite_pass_t *pass)
{
	if (pass == NULL || satellite_lock == NULL)
		return false;
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	uint32_t now_ms = hal_millis();
	satellite_service_list_pass_t shown;
	if (!satellite_service_list_pass(satellite_service, rank, now_ms, &shown)) {
		xSemaphoreGive(satellite_lock);
		return false;
	}
	int64_t now_utc_s = satellite_service->list_utc_s + (uint32_t)(now_ms - satellite_service->list_ms) / 1000u;
	pass->record_index = shown.record_index;
	pass->aos_minutes = satellite_pass_eta_minutes(shown.aos_s, now_utc_s);
	pass->maximum_elevation_deg = shown.maximum_elevation_deg;
	pass->visible_now = shown.visible_now;
	xSemaphoreGive(satellite_lock);
	return true;
}

bool radio_get_satellite_pass_summary(uint8_t record_index, satellite_record_brief_t *summary)
{
	if (summary == NULL || satellite_lock == NULL)
		return false;
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	bool valid = satellite_service_summary(satellite_service, record_index, summary);
	xSemaphoreGive(satellite_lock);
	return valid;
}

bool radio_get_satellite_oldest_tle_epoch(uint32_t *epoch)
{
	if (epoch == NULL || satellite_lock == NULL)
		return false;
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	bool valid = satellite_service_oldest_tle_epoch(satellite_service, epoch);
	xSemaphoreGive(satellite_lock);
	return valid;
}

uint32_t radio_get_satellite_generation(void)
{
	if (satellite_lock == NULL)
		return satellite_store_generation();
	xSemaphoreTake(satellite_lock, portMAX_DELAY);
	uint32_t generation = satellite_service->store_generation;
	xSemaphoreGive(satellite_lock);
	return generation;
}
#endif

#if CONFIG_DMR_ROAMING
void radio_with_roam_detail(void (*fn)(const radio_roam_detail_t *d, void *ctx), void *ctx)
{
	if (view_lock == NULL) {
		fn(&shared_roamd, ctx);	// all zero: the radio task hasn't started
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	fn(&shared_roamd, ctx);
	xSemaphoreGive(view_lock);
}
#endif

#if CONFIG_DMR_TRUNK
void radio_with_t3_view(void (*fn)(const radio_t3_view_t *x, void *ctx), void *ctx)
{
	if (view_lock == NULL) {
		fn(&shared_t3, ctx);	// all zero: the radio task hasn't started
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	fn(&shared_t3, ctx);
	xSemaphoreGive(view_lock);
}
#endif

radio_state_t radio_get_state(void)
{
	if (view_lock == NULL) {
		return RS_IDLE;		// as radio_get_view's zeroed view
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	radio_state_t st = shared_view.state;
	xSemaphoreGive(view_lock);
	return st;
}

bool radio_get_zone_pos(uint16_t *zone, uint16_t *pos, uint16_t *size)
{
	if (view_lock == NULL) {
		*zone = 0;
		*pos = 0;
		*size = 0;
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*zone = shared_view.zone_index;
	*pos = shared_view.zone_pos;
	*size = shared_view.zone_size;
	bool ready = shared_view.state != RS_TX && !shared_view.hotspot;	// radio_sm_request's busy
	xSemaphoreGive(view_lock);
	return ready;
}

uint32_t radio_view_serial(void)
{
	return shared_serial;
}

static void post(uint8_t type, int32_t arg, TickType_t wait)
{
	if (requests == NULL) {
		return;
	}
	radio_req_t req = { .type = type, .arg = arg };
	send(&req, wait);
}

void radio_req_stats(uint32_t *handled, uint32_t *dropped)
{
	*handled = req_handled;
	*dropped = req_dropped;
}


void radio_req_channel_step(int8_t dir) { post(RREQ_CH_STEP, dir, 0); }
void radio_req_zone_pos(uint16_t pos) { post(RREQ_ZONE_POS, pos, 0); }
void radio_req_zone(uint16_t index) { post(RREQ_ZONE, index, 0); }
void radio_req_vfo(bool on) { post(RREQ_VFO, on, 0); }
void radio_req_vfo_swap(void) { post(RREQ_VFO_SWAP, 0, 0); }
void radio_req_vfo_step(int8_t dir) { post(RREQ_VFO_STEP, dir, 0); }
void radio_req_vfo_copy(void) { post(RREQ_VFO_COPY, 0, 0); }
#if CONFIG_SATELLITE_TLE
bool radio_req_satellite_tracking(bool enabled, uint8_t record_index)
{
	if (requests == NULL)
		return false;
	radio_req_t req = { .type = RREQ_SATELLITE_TRACK, .arg = enabled, .arg2 = record_index };
	return send(&req, 0);
}
void radio_req_satellite_arm(void) { post(RREQ_SATELLITE_ARM, 0, 0); }
void radio_req_satellite_squelch(uint8_t value) { post(RREQ_SATELLITE_SQUELCH, value, 0); }
#endif

radio_vfo_copy_t radio_req_vfo_copy_checked(void)
{
	radio_vfo_copy_t r = VFO_COPY_NO_VFO;
	if (view_lock != NULL) {
		xSemaphoreTake(view_lock, portMAX_DELAY);
		r = radio_vfo_copy_check(&shared_view);
		xSemaphoreGive(view_lock);
	}
	if (r == VFO_COPY_OK) {
		radio_req_vfo_copy();
	}
	return r;
}
void radio_req_vfo_set(uint32_t hz) { post(RREQ_VFO_SET, (int32_t)hz, 0); }
void radio_req_vfo_tx(uint32_t hz) { post(RREQ_VFO_TX, (int32_t)hz, 0); }
void radio_req_vfo_step_size(uint32_t hz) { post(RREQ_VFO_STEP_SIZE, (int32_t)hz, 0); }
void radio_req_ptt(bool down) { radio_req_press(RADIO_PRESS_KEY, down, radio_press_mark()); }
#if CONFIG_PA_LEVEL_GUIDE
bool radio_req_pa_trial(uint32_t hz, uint8_t level, uint16_t drive, uint8_t token, bool pulse)
{
	radio_req_t req = radio_pa_trial_req(hz, level, drive, token, pulse);
	return requests != NULL && send(&req, pdMS_TO_TICKS(50));
}

// The debug link owns this short reservation while it validates and commits the settings record.
static uint8_t pa_store_seq;

void radio_pa_store_end(void)
{
	const radio_req_t req = { .type = RREQ_PA_STORE_HOLD, .arg = -(int32_t)pa_store_seq };
	(void)send(&req, portMAX_DELAY);
}

bool radio_pa_store_begin(uint32_t hz)
{
	if (requests == NULL || view_lock == NULL)
		return false;
	if (++pa_store_seq == 0u)
		pa_store_seq++;
	const radio_req_t req = { .type = RREQ_PA_STORE_HOLD, .arg = pa_store_seq, .arg2 = hz };
	if (!send(&req, pdMS_TO_TICKS(50)))
		return false;
	for (unsigned i = 0; i < 50; i++) {
		xSemaphoreTake(view_lock, portMAX_DELAY);
		bool ack = shared_view.pa_store_ack == pa_store_seq;
		bool held = shared_view.pa_store_held;
		xSemaphoreGive(view_lock);
		if (ack)
			return held;
		vTaskDelay(pdMS_TO_TICKS(2));
	}
	radio_pa_store_end();
	return false;
}

void radio_req_pa_keepalive(uint8_t token)
{
	post(RREQ_PA_KEEPALIVE, token, 0);
}

void radio_req_pa_disconnect(void)
{
	// Sticky epoch guarantees disarm even when the radio request queue is full; best-effort wake follows.
	radio_sm_pa_disconnect();
	post(RREQ_PA_TRIAL, 0, 0);
}

uint16_t radio_pa_trial_status(void)
{
	if (view_lock == NULL)
		return 0;
	xSemaphoreTake(view_lock, portMAX_DELAY);
	uint16_t status = (uint16_t)((shared_view.pa_token << 8) | shared_view.pa_trial);
	xSemaphoreGive(view_lock);
	return status;
}
#endif

void radio_req_press(radio_press_source_t source, bool down, uint32_t mark)
{
	radio_req_t r = { .type = RREQ_PTT, .arg = down, .arg2 = RADIO_PTT_FROM(RADIO_PTT_REMOTE, source) };
	switch (source) {
	case RADIO_PRESS_KEY:
		if (!CONFIG_PA_LEVEL_GUIDE) {	// with it, RADIO_PRESS_CAL_KEY tells of the physical key
			r.arg2 = RADIO_PTT_FROM(RADIO_PTT_DIRECT, source);
		}
		break;
	case RADIO_PRESS_AUDIO:
		r.arg = down ? 2 : 0;
		break;
#if CONFIG_PA_LEVEL_GUIDE
	case RADIO_PRESS_CAL_KEY:
		r.arg2 = RADIO_PTT_FROM(RADIO_PTT_CAL_KEY, source);
		break;
#endif
	case RADIO_PRESS_BURST_KEY:
		r.type = RREQ_TONE_BURST_KEY;
		r.arg2 = 0;
		break;
	default:
		break;
	}
	(void)send_edge(&r, source, mark);
}

// A press that ends by itself after max_ms: one more without a release in that time is the same press
static bool send_timed(const radio_req_t *req, radio_press_source_t source, uint32_t max_ms, uint32_t *until_ms)
{
	uint32_t mark = radio_press_mark(), now = hal_millis();
	if (requests == NULL) {
		return false;
	}
	if (req->arg != 0) {
		if ((int32_t)(now - *until_ms) >= 0) {
			(void)press_mark_held(source, false, 0);
		}
		*until_ms = now + max_ms;
	}
	return send_edge(req, source, mark);
}

void radio_req_ptt_host(bool down) { radio_req_press(RADIO_PRESS_AUDIO, down, radio_press_mark()); }
void radio_req_ptt_remote(bool down) { radio_req_press(RADIO_PRESS_NET, down, radio_press_mark()); }
#if CONFIG_PA_LEVEL_GUIDE
void radio_req_ptt_cal_key(bool down) { radio_req_press(RADIO_PRESS_CAL_KEY, down, radio_press_mark()); }
#endif
// Monitor edges must not be lost either
void radio_req_monitor(bool down) { post(RREQ_MONITOR, down, pdMS_TO_TICKS(50)); }
void radio_req_monitor_held_up(void) { post(RREQ_MONITOR, 2, pdMS_TO_TICKS(50)); }
void radio_req_power(int8_t dir) { post(RREQ_POWER, dir, 0); }
void radio_req_squelch(int8_t dir) { post(RREQ_SQUELCH, dir, 0); }
// The level must not be lost: the user looks at the bar, and the setting is already saved
void radio_req_volume(uint8_t step) { post(RREQ_VOLUME, step, pdMS_TO_TICKS(50)); }
void radio_req_volume_override(int8_t step) { post(RREQ_VOLUME_OVERRIDE, step, pdMS_TO_TICKS(50)); }
void radio_req_volume_hold(bool hold) { post(RREQ_VOLUME_HOLD, hold, pdMS_TO_TICKS(50)); }
void radio_req_clear_temporary(void) { post(RREQ_CLEAR_TEMP, 0, 0); }
#if CONFIG_REPEATER_OPERATION
void radio_req_repeater_operation(uint8_t operation) { post(RREQ_REPEATER_OPERATION, operation, 0); }
#endif
void radio_req_split(uint8_t split) { post(RREQ_SPLIT, split, 0); }
void radio_req_retune(void) { post(RREQ_RETUNE, 0, pdMS_TO_TICKS(50)); }
void radio_req_reload(void) { post(RREQ_RELOAD, 0, pdMS_TO_TICKS(50)); }
void radio_req_bandwidth(radio_bw_t bw) { post(RREQ_BANDWIDTH, bw, 0); }
void radio_req_tone(uint8_t which, subtone_t tone) { post(RREQ_TONE, radio_tone_arg(which, tone), 0); }
#if CONFIG_TONE_SEARCH
void radio_req_tone_search(radio_tone_search_t cmd) { post(RREQ_TONE_SEARCH, cmd, 0); }
#endif
#if CONFIG_MODE_SEARCH
void radio_req_mode_search(radio_mode_search_t cmd) { post(RREQ_MODE_SEARCH, cmd, 0); }
#endif
#if CONFIG_DMR
void radio_req_reply_cancel(void) { post(RREQ_REPLY_CANCEL, 0, 0); }
void radio_req_dmr_target(uint32_t id, bool private_call)
{
	post(RREQ_DMR_TARGET, (int32_t)((id & 0xFFFFFFu) | (private_call ? 1u << 24 : 0u)), 0);
}
void radio_req_dmr_contact(uint16_t index) { post(RREQ_DMR_CONTACT, index, 0); }
void radio_req_dmr_call_back(void) { post(RREQ_DMR_CALL_BACK, 0, 0); }
void radio_req_dmr_target_clear(void) { post(RREQ_DMR_TARGET_CLEAR, 0, 0); }
void radio_req_dmr_timeslot(uint8_t ts) { post(RREQ_DMR_TS, ts, 0); }
void radio_req_dmr_color_code(uint8_t cc) { post(RREQ_DMR_CC, cc, 0); }
void radio_req_vfo_sfr(uint8_t a) { post(RREQ_VFO_SFR, a, 0); }
void radio_req_dmr_hear_all(bool on) { post(RREQ_DMR_HEAR_ALL, on, 0); }
void radio_req_dual_hear_all(uint8_t side) { post(RREQ_DUAL_HEAR_ALL, side, 0); }
// A lost focus change would send the next PTT to the wrong target: wait a little for room in the queue
void radio_req_dmr_focus(uint32_t id, bool private_call)
{
	post(RREQ_DMR_FOCUS, (int32_t)((id & 0xFFFFFFu) | (private_call ? 1u << 24 : 0u)), pdMS_TO_TICKS(20));
}
#if CONFIG_DMR_PRIVACY
void radio_req_dmr_privacy(uint8_t type, uint16_t key) { post(RREQ_DMR_PRIVACY, (int32_t)(((uint32_t)type << 16) | key), 0); }
#endif
#endif

static void post_pair(uint8_t type, int32_t arg, uint32_t arg2, TickType_t wait)
{
	if (requests == NULL) {
		return;
	}
	radio_req_t req = { .type = type, .arg = arg, .arg2 = arg2 };
	send(&req, wait);
}

#if CONFIG_DMR || CONFIG_P25 || CONFIG_NXDN || CONFIG_YSF
void radio_req_mode(uint8_t mode) { post(RREQ_MODE, mode, 0); }
#endif
#if CONFIG_RADIO_DETOUR
bool radio_req_detour(uint8_t op, uint32_t backstop_ms)
{
	if (requests == NULL) {
		return false;
	}
	radio_req_t req = { .type = RREQ_DETOUR, .arg = op, .arg2 = backstop_ms };
	if (xQueueSend(requests, &req, pdMS_TO_TICKS(50)) != pdTRUE) {
		req_dropped++;
		return false;	// the caller tries again
	}
	return true;
}

bool radio_detour_armed(void)
{
	if (view_lock == NULL) {
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	bool armed = shared_view.detour.armed;
	xSemaphoreGive(view_lock);
	return armed;
}

void radio_get_detour(radio_detour_view_t *d)
{
	if (view_lock == NULL) {
		memset(d, 0, sizeof(*d));
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*d = shared_view.detour;
	xSemaphoreGive(view_lock);
}
#endif
#if CONFIG_P25
void radio_req_p25_settings(const radio_p25_settings_t *s, uint32_t target, uint32_t edit)
{
	if (view_lock != NULL) {
		const radio_req_t req = { .type = RREQ_P25_SET, .arg = (int32_t)edit, .arg2 = target,
					  .air_settings.p25 = *s };
		send(&req, pdMS_TO_TICKS(50));
	}
}
#endif
#if CONFIG_P25_PARROT
bool radio_req_p25_parrot(uint8_t command, bool agc, int8_t target_dbfs)
{
	return radio_req_codec_diagnostic(command, agc, target_dbfs, CODEC_DIAG_P25, CONFIG_TX_DC_BLOCK);
}

bool radio_req_codec_diagnostic(uint8_t command, bool agc, int8_t target_dbfs, uint8_t mode, bool dc)
{
	if (requests == NULL) return false;
	radio_req_t req = { .type = RREQ_P25_PARROT, .arg = command,
		.arg2 = (uint8_t)target_dbfs | (agc ? 256u : 0u) | ((uint32_t)mode << 9) | (dc ? 1024u : 0u) };
	if (command == P25_PARROT_CLOSE) {
		parrot_request_state = P25_PARROT_CLOSING;
		// A full queue can delay exit, but the next radio turn must give the stream back.
		if (!send(&req, 0))
			parrot_close_pending = true;
		return true;
	}
	if (command != P25_PARROT_OPEN)
		return send(&req, 0);
	if (parrot_request_state != P25_PARROT_OFF)
		return false;
	parrot_request_state = P25_PARROT_OPENING;
	if (send(&req, 0))
		return true;
	parrot_request_state = P25_PARROT_OFF;
	return false;
}

uint8_t radio_p25_parrot_state(void) { return parrot_request_state; }
#endif
#if CONFIG_NXDN
void radio_req_nxdn_settings(const radio_nxdn_settings_t *s, uint32_t target, uint32_t edit)
{
	if (view_lock != NULL) {
		const radio_req_t req = { .type = RREQ_NXDN_SET, .arg = (int32_t)edit, .arg2 = target,
					  .air_settings.nxdn = *s };
		send(&req, pdMS_TO_TICKS(50));
	}
}
#endif
#if CONFIG_M17
void radio_req_m17_settings(const radio_m17_settings_t *s, uint32_t target, uint32_t edit)
{
	if (view_lock != NULL) {
		const radio_req_t req = { .type = RREQ_M17_SET, .arg = (int32_t)edit, .arg2 = target,
					  .air_settings.m17 = *s };
		send(&req, pdMS_TO_TICKS(50));
	}
}
#endif
#if CONFIG_YSF
void radio_req_ysf_settings(const radio_ysf_settings_t *s, uint32_t target, uint32_t edit)
{
	if (view_lock != NULL) {
		const radio_req_t req = { .type = RREQ_YSF_SET, .arg = (int32_t)edit, .arg2 = target,
					  .air_settings.ysf = *s };
		send(&req, pdMS_TO_TICKS(50));
	}
}

void radio_req_ysf_wx(uint8_t cmd, uint32_t arg, const char *text)
{
	uint32_t mark = radio_press_mark();	// before the lock
	if (requests == NULL) {
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	pending_wx.cmd = cmd;
	pending_wx.arg = arg;
	memset(pending_wx.text, 0, sizeof pending_wx.text);
	if (text != NULL)
		strncpy(pending_wx.text, text, YSF_WX_TEXT_LEN);
	xSemaphoreGive(view_lock);
	const radio_req_t req = { .type = RREQ_YSF_WX };
	(void)send_press(&req, pdMS_TO_TICKS(50), mark);
}
#endif

#if CONFIG_AIR_RAW
// The air interface bench's way to the radio (debuglink_air_core_t), from the debug link task. Enter and keying wait
// for the radio task's answer: it runs above the debug link, so it is normally there when the post returns, but a
// retune or a keying may sleep (a synthesizer locking). The unkey comes from the modem's task too: it only posts
static uint32_t bench_until_ms;	// send_timed

static bool bench_wait(uint8_t type, int32_t arg, uint32_t arg2)
{
	uint8_t seq = ++bench_seq;
	const radio_req_t req = { .type = type, .arg = arg | ((int32_t)seq << 8), .arg2 = arg2 };
	if (type == RREQ_AIR_TX) {
		(void)send_timed(&req, RADIO_PRESS_BENCH, arg2, &bench_until_ms);
	} else if (requests != NULL) {
		(void)send(&req, pdMS_TO_TICKS(50));
	}
	for (int i = 0; i < 50 && bench_ack != seq; i++) {
		vTaskDelay(pdMS_TO_TICKS(2));
	}
	return bench_ack == seq;
}

static bool bench_enter(void)
{
	return bench_held || (bench_wait(RREQ_AIR_BENCH, 1, 0) && bench_held);
}

static void bench_leave(void)
{
	post_pair(RREQ_AIR_BENCH, 0, 0, pdMS_TO_TICKS(50));	// must not be lost: the channel comes back with it
}

static bool bench_tx(bool on, uint16_t max_ms)
{
	if (!on) {
		const radio_req_t req = { .type = RREQ_AIR_TX };
		if (requests != NULL) {
			(void)press_mark_held(RADIO_PRESS_BENCH, false, 0);
			(void)post_request(&req, 0);
		}
		return true;
	}
	return bench_wait(RREQ_AIR_TX, 1, max_ms) && bench_keyed;
}

static const debuglink_air_core_t bench_core = { bench_enter, bench_leave, bench_tx };
#endif

void radio_req_scan(uint8_t cmd) { post(RREQ_SCAN, cmd, 0); }
void radio_req_scan_heard(uint16_t number) { post(RREQ_SCAN, RSCAN_LAST_HEARD, number); }
void radio_req_mic_input(int8_t steps) { post_pair(RREQ_MIC, RADIO_MIC_INPUT, (uint32_t)(int32_t)steps, 0); }
#if CONFIG_MIC_TEST
bool radio_req_mic_test(uint8_t command)
{
	if (requests == NULL)
		return false;
	radio_req_t req = { .type = RREQ_MIC_TEST, .arg = command };
	if (command == RADIO_MIC_TEST_CLOSE) {
		mic_test_request_state = MIC_TEST_CLOSING;
		// A full queue may delay the close, but the next radio turn gives the receiver back
		if (!send(&req, 0))
			mic_test_close_pending = true;
		return true;
	}
	if (command != RADIO_MIC_TEST_OPEN)
		return send(&req, 0);
	if (mic_test_request_state != MIC_TEST_OFF && mic_test_request_state != MIC_TEST_REFUSED)
		return false;
	mic_test_request_state = MIC_TEST_OPENING;
	if (send(&req, 0))
		return true;
	mic_test_request_state = MIC_TEST_OFF;
	return false;
}

uint8_t radio_mic_test_state(void) { return mic_test_request_state; }
#endif
void radio_req_scan_vfo(uint32_t lo_hz, uint32_t hi_hz) { post_pair(RREQ_SCAN_VFO, (int32_t)lo_hz, hi_hz, 0); }
void radio_req_scan_dual(uint16_t pos) { post_pair(RREQ_SCAN, RSCAN_DUAL, pos, 0); }
#if CONFIG_QUICK_WATCH
void radio_req_quickwatch(int32_t arg, uint32_t arg2)
{
	post_pair(RREQ_QUICKWATCH, arg, arg2, 0);
}

bool radio_get_quickwatch(quickwatch_t *out)
{
	if (view_lock == NULL || out == NULL) {
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*out = shared_quickwatch;
	xSemaphoreGive(view_lock);
	return true;
}
#endif
bool radio_press_on_air(radio_press_source_t source)
{
	return (keys_on_air >> source & 1u) != 0;
}

bool radio_dtmf_ready(void)
{
	return dtmf_ready;
}

// A lost key up would hold the tone until PTT is released: wait a little for room, as PTT does. Without CONFIG_DTMF
// the radio core drops it
void radio_req_dtmf(char digit, bool down) { post(RREQ_DTMF, (uint8_t)digit | (down ? 0x100 : 0), pdMS_TO_TICKS(50)); }

void radio_req_dual(const radio_dual_ref_t ref[2], uint8_t sel)
{
	if (ref == NULL) {
		post_pair(RREQ_DUAL, 0, 0, 0);
		return;
	}
	post_pair(RREQ_DUAL, (int32_t)radio_dual_arg(&ref[0], sel == 0), radio_dual_arg(&ref[1], sel != 0), 0);
}

#if CONFIG_SCAN
bool radio_get_scan_heard(unsigned i, radio_scan_heard_t *out)
{
	if (out == NULL || i >= RADIO_SCAN_HEARD_MAX) {
		return false;
	}
	// Seqlock on sm.heard_seq: the radio task writes the store without a second BSS snapshot.
	// Every reader must run below the radio task (UI does); otherwise the odd-seq spin can livelock.
	for (;;) {
		uint32_t s1 = sm.heard_seq;
		__atomic_signal_fence(__ATOMIC_SEQ_CST);
		if (s1 & 1u) {
			continue;	// writer in progress
		}
		*out = sm.heard[i];
		__atomic_signal_fence(__ATOMIC_SEQ_CST);
		uint32_t s2 = sm.heard_seq;
		if (s1 == s2) {
			break;
		}
	}
	return out->number != 0;
}
#endif

bool radio_get_vfo(uint8_t index, channel_t *out)
{
#if CONFIG_DUAL_WATCH
	if (view_lock == NULL) {
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*out = shared_vfo[index & 1u];
	bool ok = shared_vfo_ok[index & 1u];
	xSemaphoreGive(view_lock);
	return ok;
#else
	(void)index;
	(void)out;
	return false;
#endif
}
bool radio_get_dual(radio_dual_ref_t ref[2], uint8_t *sel, uint8_t *at)
{
#if CONFIG_SCAN
	if (view_lock == NULL) {
		return false;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	ref[0] = shared_dual[0];
	ref[1] = shared_dual[1];
	*sel = shared_dual_sel;
	*at = shared_dual_at;
	bool on = shared_dual_on;
	xSemaphoreGive(view_lock);
	return on;
#else
	(void)ref;
	(void)sel;
	(void)at;
	return false;
#endif
}
void radio_req_beep(uint8_t b) { post(RREQ_BEEP, b, 0); }
void radio_req_say(uint8_t what, uint32_t hash) { post_pair(RREQ_SAY, what, hash, 0); }
void radio_req_beep_after(uint8_t b, uint32_t delay_ms) { post_pair(RREQ_BEEP, b, delay_ms, 0); }
void radio_req_vibrate(uint8_t pattern) { post(RREQ_VIBRATE, pattern, 0); }
void radio_req_roam(uint8_t cmd) { post(RREQ_ROAM, cmd, 0); }
void radio_req_t3(uint8_t cmd) { post(RREQ_T3, cmd, 0); }
void radio_req_t3_poll(uint32_t dst) { post_pair(RREQ_T3_POLL, 0, dst, 0); }
void radio_req_t3_dial(const char *digits)
{
#if CONFIG_DMR_TRUNK_GW
	uint32_t w[2];
	radio_t3_dial_args(digits, w);
	post_pair(RREQ_T3_DIAL, (int32_t)w[0], w[1], 0);
#else
	(void)digits;
#endif
}
// A lost release would leave the burst keyed until the time-out
void radio_req_tone_burst(bool on, uint32_t max_ms)
{
	static uint32_t until_ms;	// the debug link task's
	const radio_req_t req = { .type = RREQ_TONE_BURST, .arg = on, .arg2 = max_ms };
	(void)send_timed(&req, RADIO_PRESS_BURST, max_ms, &until_ms);
}
void radio_req_tone_burst_key(bool down) { radio_req_press(RADIO_PRESS_BURST_KEY, down, radio_press_mark()); }

void radio_set_settings(const radio_settings_t *s)
{
	if (view_lock == NULL) {
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	pending_settings = *s;
	if (s->tx_inhibit) {
		tx_lift = false;
		block_tx(true);
	} else if ((tx_block || shared_settings.tx_inhibit) && !tx_lift) {
		block_tx(true);
		tx_lift = true;
		tx_behind = requests != NULL ? (uint8_t)uxQueueMessagesWaiting(requests) : 0;
	}
	if (settings_taken == settings_sent) {
		settings_behind = requests != NULL ? (uint8_t)uxQueueMessagesWaiting(requests) : 0;
	}
	settings_sent++;
	xSemaphoreGive(view_lock);
	if (requests != NULL) {
		// Wakes the radio task. Not send(): with no room nothing is lost, the settings have their place already
		radio_req_t req = { .type = RREQ_SETTINGS };
		(void)xQueueSend(requests, &req, 0);
	}
}

void radio_get_settings(radio_settings_t *s)
{
	if (view_lock == NULL) {
		radio_settings_default(s);
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*s = settings_published == settings_sent ? shared_settings : pending_settings;
	xSemaphoreGive(view_lock);
}

void radio_get_sfr_settings(uint8_t *rx, uint8_t *cwid)
{
	*rx = 0;		// the defaults (radio_settings_default), before the task runs
	*cwid = 0;
	if (view_lock == NULL) {
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	const radio_settings_t *p = settings_published == settings_sent ? &shared_settings : &pending_settings;
	*rx = p->sfr_rx;
	*cwid = p->sfr_cwid;
	xSemaphoreGive(view_lock);
}

void radio_req_power_off(void)
{
	power_off_busy = true;
	post(RREQ_POWER_OFF, 0, pdMS_TO_TICKS(50));
}

void radio_req_power_off_cancel(void)
{
	power_off_busy = false;
	post(RREQ_POWER_OFF, 1, pdMS_TO_TICKS(50));
}

bool radio_power_off_busy(void)
{
	return power_off_busy;
}

bool radio_power_off_wanted(void)
{
	return power_off_wanted;
}

void radio_backlight_cfg(uint16_t *dim_s, uint16_t *off_s, uint8_t *batt_level)
{
	if (view_lock == NULL) {
		*dim_s = 0;
		*off_s = 0;
		*batt_level = BATT_OK;
		return;
	}
	xSemaphoreTake(view_lock, portMAX_DELAY);
	*dim_s = shared_settings.backlight_dim_s;
	*off_s = shared_settings.backlight_off_s;
	*batt_level = shared_view.battery;
	xSemaphoreGive(view_lock);
}

uint8_t radio_backlight_pct(uint8_t brightness, uint32_t idle_ms)
{
	if (view_lock == NULL) {
		return brightness;
	}
	uint16_t dim_s, off_s;
	uint8_t level;
	radio_backlight_cfg(&dim_s, &off_s, &level);
	return batt_backlight_pct(brightness, dim_s, off_s, idle_ms, level);
}

#if CONFIG_HOTSPOT
uint32_t radio_hotspot_serial(void)
{
	return radio_hs_serial();
}
#endif
