// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A setting from the menu to the flash: the menu's settings code, the radio core's task, its state machine, the settings
// store and a simulated flash, all real; only the RTOS, the codeplug (empty) and the radio's chips are faked. What the
// menu shows must be in force and saved, also when the request queue was full and after several changes in a row
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "radio/radio_task.c"
#include "codeplug/codeplug_kv.h"
#include "input/input.h"
#include "settings/settings.h"
#include "sim/dmr_sim_modem.h"
#include "sim/sim_flash.h"
#include "storage/storage.h"
#include "ui/ui_svc.h"

static int fails;
#define CHECK(c)	do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

// ---- the RTOS: the radio task runs from run() until its wait would pass run_until ----
static uint32_t now, run_until;
static jmp_buf done;
static void (*task_fn)(void *);

uint32_t hal_millis(void) { return now; }
uint32_t hal_micros(void) { return now * 1000u; }
TickType_t xTaskGetTickCount(void) { return now; }
void vTaskSuspendAll(void) {}
BaseType_t xTaskResumeAll(void) { return pdTRUE; }
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack, void *arg, UBaseType_t priority, void *handle)
{
	task_fn = task;
	return pdPASS;
}

static void run(uint32_t ms)
{
	run_until = now + ms;
	if (setjmp(done) == 0) {
		task_fn(NULL);
	}
}

// Another task that comes in while the radio task holds the lock needs it too: it runs as the lock is given back
static int held;
static void (*at_unlock)(void);
static void (*before_lock)(void);	// other tasks' work while the next one to ask for the lock is stopped just before that
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &held; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
	void (*fn)(void) = before_lock;
	before_lock = NULL;
	if (fn != NULL) {
		fn();
	}
	CHECK(held == 0);
	held++;
	return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
	CHECK(held == 1);
	held--;
	void (*fn)(void) = at_unlock;
	at_unlock = NULL;
	if (fn != NULL) {
		fn();
	}
	return pdTRUE;
}

static radio_req_t q[RADIO_QUEUE_LEN];
static unsigned q_len;
// A sender stopped in xQueueSend with its request made: preempted before it looks at the queue (hold_next), or waiting
// for room while other tasks run (on_blocked). admit() lets it in
static bool hold_next, has_stopped;
static void (*on_blocked)(void);
static radio_req_t stopped;
static void admit(void)
{
	CHECK(has_stopped && q_len < RADIO_QUEUE_LEN);
	q[q_len++] = stopped;
	has_stopped = false;
}
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size) { q_len = 0; return q; }
BaseType_t xQueueSend(QueueHandle_t h, const void *item, TickType_t wait)
{
	if (hold_next || (q_len == RADIO_QUEUE_LEN && wait > 0 && on_blocked != NULL)) {
		void (*fn)(void) = hold_next ? NULL : on_blocked;
		hold_next = false;
		on_blocked = NULL;
		stopped = *(const radio_req_t *)item;
		has_stopped = true;
		if (fn != NULL) {
			fn();
		}
		return pdTRUE;
	}
	if (q_len == RADIO_QUEUE_LEN) {
		now += wait;	// the radio task doesn't run meanwhile: the sender waits in vain
		return 0;
	}
	q[q_len++] = *(const radio_req_t *)item;
	return pdTRUE;
}
static void idle(TickType_t wait)
{
	if (wait > 0 && (int32_t)(now + wait - run_until) > 0) {
		longjmp(done, 1);
	}
	now += wait;
}
BaseType_t xQueuePeek(QueueHandle_t h, void *item, TickType_t wait)
{
	if (q_len > 0) {
		*(radio_req_t *)item = q[0];
		return pdTRUE;
	}
	idle(wait);
	return 0;
}
// Another task's work while the radio task runs: called as each request leaves the queue (its slot is free by then)
static void (*on_receive)(void);
BaseType_t xQueueReceive(QueueHandle_t h, void *item, TickType_t wait)
{
	if (q_len > 0) {
		*(radio_req_t *)item = q[0];
		memmove(&q[0], &q[1], --q_len * sizeof(q[0]));
		if (on_receive != NULL && held != 0) {
			at_unlock = on_receive;
		} else if (on_receive != NULL) {
			on_receive();
		}
		return pdTRUE;
	}
	idle(wait);
	return 0;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t h) { return q_len; }
UBaseType_t uxQueueSpacesAvailable(QueueHandle_t h) { return RADIO_QUEUE_LEN - q_len; }

// ---- the radio's chips: nothing is received, and keying is counted and refused, or with tx_ok set accepted ----
static unsigned tx_calls, tones;
static bool tx_ok, pa_on;	// pa_on: keyed, or armed for the modem's bursts
static void r_init(void) {}
static void r_set_mode(radio_mode_t m) {}
static bool r_rx(uint32_t hz, radio_bw_t bw, const subtone_t *t) { return true; }
static bool r_tx(uint32_t hz, radio_bw_t bw, uint8_t p, const subtone_t *t) { tx_calls++; pa_on = tx_ok; return tx_ok; }
static void r_tx_off(void) { pa_on = false; }
static bool r_tx_tone(uint16_t hz) { tones += hz != 0; return true; }
static void r_status(radio_status_t *st) { memset(st, 0, sizeof(*st)); st->rssi_dbm = -130; }
static void r_audio(bool on) {}
static const hal_radio_t fake_radio = { .init = r_init, .set_mode = r_set_mode, .rx = r_rx, .tx = r_tx, .tx_off = r_tx_off, .tx_tone = r_tx_tone,
					.status = r_status, .audio = r_audio };
static void p_led(uint8_t which, bool on) {}
static const hal_power_t fake_power = { .led = p_led };
static const band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
static const char *const power_names[] = { "Low", "High" };
const board_t board = { .name = "test", .bands = bands, .band_count = 2, .power_count = 2, .power_names = power_names,
			.radio = &fake_radio, .power = &fake_power, .flash = &sim_flash, .dmr = &sim_modem };

// ---- an empty codeplug, and the tasks this test leaves out ----
codeplug_source_t codeplug_source(void) { return CODEPLUG_BUILTIN; }
codeplug_source_t codeplug_reload(void) { return CODEPLUG_BUILTIN; }
uint32_t codeplug_serial(void) { return 1; }
bool codeplug_foreign(void) { return false; }
bool codeplug_start_new(void) { return false; }
void codeplug_accept(bool on) {}
bool codeplug_channel(uint16_t n, channel_t *out) { return false; }
bool codeplug_set_channel(uint16_t n, const channel_t *ch) { return false; }
bool codeplug_delete_channel(uint16_t n) { return false; }
uint16_t codeplug_all_count(void) { return 0; }
uint16_t codeplug_all_channel(uint16_t pos) { return 0; }
uint16_t codeplug_all_pos(uint16_t n) { return 0; }
uint16_t codeplug_zone_count(void) { return 0; }
bool codeplug_zone(uint16_t i, zone_t *out) { return false; }
bool codeplug_set_zone(uint16_t i, const zone_t *z) { return false; }
bool codeplug_delete_zone(uint16_t i) { return false; }
bool codeplug_zones_stored(void) { return false; }
uint16_t codeplug_zone_capacity(void) { return 0; }
uint16_t codeplug_zone_written(void) { return 0; }
uint16_t codeplug_zone_add_index(void) { return 0; }
bool codeplug_contact(uint16_t index, contact_t *out) { return false; }
bool codeplug_set_contact(uint16_t index, const contact_t *c) { return false; }
bool codeplug_contact_find(uint32_t id, bool group, contact_t *out) { return false; }
bool codeplug_contacts_each(codeplug_contact_fn fn, void *ctx) { return true; }
bool codeplug_listen_list(uint16_t index, listen_list_t *out) { return false; }
bool codeplug_dmr_settings(codeplug_dmr_settings_t *out) { return false; }
uint32_t codeplug_dmr_id(void) { return 0; }
bool codeplug_set_dmr_id(uint32_t id) { return false; }
bool codeplug_quick_keys(uint16_t out[CODEPLUG_QUICK_KEYS]) { return false; }
bool codeplug_set_quick_keys(const uint16_t in[CODEPLUG_QUICK_KEYS]) { return false; }
void codeplug_boot_text(char line1[CODEPLUG_NAME_LEN + 1], char line2[CODEPLUG_NAME_LEN + 1]) { line1[0] = line2[0] = 0; }
bool codeplug_set_boot_text(const char *line1, const char *line2) { return false; }
void codeplug_radio_name(char out[CODEPLUG_NAME_LEN + 1]) { out[0] = 0; }
bool codeplug_set_radio_name(const char *name) { return false; }
int codeplug_kv_get(uint16_t key, void *buf, uint16_t max) { return -1; }
uint8_t codeplug_kv_serial(void) { return 1; }
bool codeplug_kv_set(uint16_t key, const void *value, uint16_t len) { return false; }
bool codeplug_kv_remove(uint16_t key) { return false; }
void codeplug_kv_begin(codeplug_kv_cursor_t *c, uint16_t lo, uint16_t hi) {}
int codeplug_kv_next(codeplug_kv_cursor_t *c, uint16_t *key, void *buf, uint16_t max) { return -1; }
bool codeplug_kv_write(const codeplug_kv_op_t *ops, uint8_t n) { return false; }
bool dmr_iddb_lookup(uint32_t id, char *out, size_t len) { return false; }
bool crash_reboot(const hal_system_t *sys, uint8_t mode, uint8_t why) { return false; }
void storage_lock(void) {}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}
void hostlink_set_hotspot_allowed(bool on) {}
void hostlink_settings_changed(void) {}
void input_set_timing(uint16_t l, uint16_t r) {}
void input_set_ptt_block(bool b) {}
void input_set_dtmf_block(bool b) {}
void input_set_keymap(const keymap_entry_t *map) {}
int32_t ui_svc_ram_get(uint8_t id) { return 0; }
bool ui_svc_ram_set(uint8_t id, int32_t v) { return false; }
bool ui_notify(const ui_event_t *ev) { return true; }

// ---- the test ----
static const hal_flash_map_t map = {
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_flash = 0x20000u, .openfw_end = 0x30000u, .native_addr = 0x30000u, .native_size = 0x4000u,
};

static void boot(void)
{
	sim_flash_power_on();
	CHECK(storage_init());
	settings_init();
	radio_core_start();
	run(RADIO_POLL_MS);
}

// Requests that change no setting, until the queue has no room
static void fill_queue(void)
{
	while (q_len < RADIO_QUEUE_LEN) {
		radio_req_monitor(false);
	}
}

static void menu_set(uint8_t id, int32_t value)
{
	CHECK(ui_svc_setting_set(id, value));
	ui_svc_apply(id, value);
	CHECK(ui_svc_setting_get(id) == value);		// shown at once
}

// The saved record without the fields this test changes: everything else must stay as it was
static void others(settings_t *st)
{
	settings_read(st);
	st->rs_tot_s = 0;
	st->rs_backlight_dim_s = st->rs_backlight_off_s = 0;
}

static unsigned receives;

static void ptt_once(void)
{
	if (++receives == 1) {
		radio_req_ptt_remote(true);
	}
}

static void set_inhibit(bool on)
{
	radio_settings_t s;
	radio_get_settings(&s);
	s.tx_inhibit = on;
	radio_set_settings(&s);
}

// Lets go of the PTT and allows transmitting again, so that the next case starts from rest
static void rest(void)
{
	on_receive = NULL;
	radio_req_ptt_remote(false);
	set_inhibit(false);
	run(4 * RADIO_POLL_MS);
	CHECK(sm.view.state != RS_TX && sm.view.state != RS_TX_DENIED && !sm.set.tx_inhibit);
	receives = 0;
	tx_calls = 0;
}

// The PTT that is down was refused by TX inhibit and the chip not touched
static bool refused(void)
{
	return tx_calls == 0 && sm.view.state == RS_TX_DENIED && sm.view.tx_deny == TXDENY_INHIBIT;
}

// What the user has to do then: let go and press again. That reaches the chip, once; the release alone doesn't
static bool fresh_press(void)
{
	on_receive = NULL;
	tx_calls = 0;
	radio_req_ptt_remote(false);
	run(4 * RADIO_POLL_MS);
	bool quiet = tx_calls == 0 && sm.view.state != RS_TX_DENIED;
	radio_req_ptt_remote(true);
	run(RADIO_POLL_MS);
	return quiet && tx_calls == 1 && sm.view.tx_deny != TXDENY_INHIBIT;
}

// PTT and TX inhibit, with the queue full and with one slot free
static void test_ptt_order(void)
{
	for (unsigned room = 0; room < 2; room++) {
		// Normal operation: a PTT with nothing in its way gets to the chip
		rest();
		radio_req_ptt_remote(true);
		run(RADIO_POLL_MS);
		CHECK(tx_calls == 1 && sm.view.tx_deny != TXDENY_INHIBIT);

		// The inhibit, then a PTT into the first slot that gets free: refused before the chip is touched
		rest();
		while (q_len < RADIO_QUEUE_LEN - room) {
			radio_req_monitor(false);
		}
		set_inhibit(true);
		on_receive = ptt_once;
		run(RADIO_POLL_MS);
		CHECK(tx_calls == 0);
		CHECK(sm.view.state == RS_TX_DENIED && sm.view.tx_deny == TXDENY_INHIBIT);
		CHECK(sm.set.tx_inhibit);

		// A PTT, then the inhibit before the PTT is handled: refused, the inhibit counts from when it is set
		rest();
		while (q_len < RADIO_QUEUE_LEN - room - 1u) {
			radio_req_monitor(false);
		}
		radio_req_ptt_remote(true);
		set_inhibit(true);
		run(RADIO_POLL_MS);
		CHECK(refused() && sm.set.tx_inhibit);

		// The inhibit taken off, then a PTT while the requests from before that are still handled: refused. Let go
		// and pressed again, it gets to the chip
		rest();
		set_inhibit(true);
		run(RADIO_POLL_MS);
		while (q_len < RADIO_QUEUE_LEN - room) {
			radio_req_monitor(false);
		}
		set_inhibit(false);
		on_receive = ptt_once;
		run(RADIO_POLL_MS);
		CHECK(refused() && !sm.set.tx_inhibit);
		CHECK(fresh_press());
	}
	rest();
}

// A PTT whose sender was stopped before the inhibit was sent, and let in after it: preempted before it looked at the
// queue, or waiting for room; let into the first freed slot or the second. Refused, the chip never touched
static unsigned admit_at;
static void inhibit_on(void) { set_inhibit(true); }
static void admit_ptt(void)
{
	if (++receives == admit_at) {
		admit();
	} else if (receives <= 2) {
		radio_req_monitor(false);
	}
}

static void test_stopped_ptt(void)
{
	for (unsigned c = 0; c < 4; c++) {
		rest();
		admit_at = 1u + (c >> 1);
		if (c & 1u) {
			hold_next = true;
			radio_req_ptt_remote(true);
			fill_queue();
			set_inhibit(true);
		} else {
			fill_queue();
			on_blocked = inhibit_on;
			radio_req_ptt_remote(true);
		}
		CHECK(has_stopped && q_len == RADIO_QUEUE_LEN);
		on_receive = admit_ptt;
		run(RADIO_POLL_MS);
		CHECK(!has_stopped && tx_calls == 0);
		CHECK(sm.view.state == RS_TX_DENIED && sm.view.tx_deny == TXDENY_INHIBIT);
	}
	// Let in before the inhibit, not handled yet: refused too
	rest();
	hold_next = true;
	radio_req_ptt_remote(true);
	admit();
	set_inhibit(true);
	run(RADIO_POLL_MS);
	CHECK(refused() && sm.set.tx_inhibit);
	rest();
}

// Transmitting is inhibited and at rest
static void inhibited(void)
{
	rest();
	set_inhibit(true);
	run(RADIO_POLL_MS);
	CHECK(sm.set.tx_inhibit && tx_calls == 0);
	receives = 0;
}

// Each request handled is followed by a new one, up to receive number busy_until. On the way a PTT and the end of the
// inhibit, at the receives given
static unsigned press_at, clear_at, busy_until;
static bool clear_late;
static void busy(void)
{
	receives++;
	if (receives == press_at) {
		radio_req_ptt_remote(true);
	} else if (receives < busy_until) {
		radio_req_monitor(false);
	}
	if (receives == clear_at) {
		set_inhibit(false);
	}
	if (receives > clear_at + RADIO_QUEUE_LEN + 2u && sm.set.tx_inhibit) {
		clear_late = true;	// held back by requests that came after it
	}
}

// A timer edit waiting behind a full queue, then a PTT, then the inhibit taken off, while requests keep coming: the
// clear must not take the edit's place, ahead of the PTT. With the inhibit saved and in force since the start
static void test_clear_after_edit(void)
{
	for (press_at = 0; press_at <= 18; press_at++) {
		for (clear_at = press_at; clear_at <= 20; clear_at++) {
			inhibited();
			if (press_at == 1 && clear_at == 2) {
				CHECK(settings_flush());
				boot();
				CHECK(sm.set.tx_inhibit);
			}
			int32_t tot = 30 + 30 * (int32_t)(clear_at % 5u);
			if (press_at == 0) {
				radio_req_ptt_remote(true);
			}
			fill_queue();
			menu_set(UI_SET_TOT_S, tot);
			if (clear_at == 0) {
				set_inhibit(false);
			}
			receives = 0;
			busy_until = 55;
			clear_late = false;
			on_receive = busy;
			run(RADIO_POLL_MS);
			on_receive = NULL;
			CHECK(receives >= 55 && !clear_late);
			CHECK(refused() && !sm.set.tx_inhibit && sm.set.tot_s == tot);
			settings_t st;
			settings_read(&st);
			CHECK(st.rs_tot_s == tot);
			// Still held, also with the press sent again: nothing keys by itself
			run(500);
			radio_req_ptt_remote(true);
			run(RADIO_POLL_MS);
			CHECK(refused());
			CHECK(fresh_press());
		}
	}
	// A press made once the requests from before the clear are done keys, though the queue never runs empty
	inhibited();
	fill_queue();
	press_at = 24;
	clear_at = 2;
	busy_until = 55;
	on_receive = busy;
	run(RADIO_POLL_MS);
	on_receive = NULL;
	CHECK(receives >= 55 && tx_calls == 1);
}

// Every way to start a transmission that this build has: made under the inhibit and still queued at the clear, or its
// sender stopped until long after it
static void ptt(void) { radio_req_ptt(true); }
static void ptt_host(void) { radio_req_ptt_host(true); }
static void ptt_remote(void) { radio_req_ptt_remote(true); }
#if CONFIG_PA_LEVEL_GUIDE
static void ptt_cal(void) { radio_req_ptt_cal_key(true); }
#endif
static void burst(void) { radio_req_tone_burst(true, 500); }
static void burst_key(void) { radio_req_tone_burst_key(true); }
static void burst_up(void)
{
	radio_req_tone_burst(false, 0);
	radio_req_tone_burst_key(false);
	radio_req_ptt(false);
	radio_req_ptt_host(false);
	radio_req_ptt_remote(false);
	run(1000);
}
static void (*const producers[])(void) = {
	ptt, ptt_host, ptt_remote, burst, burst_key,
#if CONFIG_PA_LEVEL_GUIDE
	ptt_cal,
#endif
};
static void inhibit_off(void) { set_inhibit(false); }

static void test_producers(void)
{
	for (unsigned i = 0; i < sizeof(producers) / sizeof(producers[0]); i++) {
		rest();
		producers[i]();
		run(RADIO_POLL_MS);
		CHECK(tx_calls == 1);		// allowed: it keys
		burst_up();
		// Queued, then the clear behind it
		inhibited();
		producers[i]();
		set_inhibit(false);
		run(500);
		CHECK(tx_calls == 0 && !sm.set.tx_inhibit);
		burst_up();
		// Stopped before the queue under the inhibit, or waiting for room as the inhibit goes; let in afterwards
		for (unsigned c = 0; c < 2; c++) {
			inhibited();
			if (c == 0) {
				hold_next = true;
				producers[i]();
				set_inhibit(false);
			} else {
				fill_queue();
				on_blocked = inhibit_off;
				producers[i]();
			}
			run(4 * RADIO_POLL_MS);
			CHECK(has_stopped && !sm.set.tx_inhibit);
			admit();
			run(500);
			CHECK(tx_calls == 0);
			burst_up();
			CHECK(fresh_press());
		}
		// Made while transmitting was allowed, let in after an inhibit that came and went
		rest();
		hold_next = true;
		producers[i]();
		set_inhibit(true);
		set_inhibit(false);
		run(4 * RADIO_POLL_MS);
		admit();
		run(500);
		CHECK(tx_calls == 0);
		burst_up();
	}
	rest();
}

// The sender stopped before it asks for the lock, over a whole inhibit: what it brings is from before that, or from the
// middle of it. With the changes taken in one by one, and both behind a full queue
static bool one_by_one;
static void on_and_off(void)
{
	if (!one_by_one) {
		fill_queue();
	}
	set_inhibit(true);
	if (one_by_one) {
		run(4 * RADIO_POLL_MS);
	}
	set_inhibit(false);
	run(20 * RADIO_POLL_MS);
}

static void only_off(void)
{
	set_inhibit(false);
	run(20 * RADIO_POLL_MS);
}

static void test_stopped_before_lock(void)
{
	for (unsigned i = 0; i < sizeof(producers) / sizeof(producers[0]); i++) {
		for (unsigned c = 0; c < 3; c++) {
			one_by_one = c == 1;
			burst_up();
			rest();
			if (c == 2) {
				inhibited();
			}
			before_lock = c == 2 ? only_off : on_and_off;
			producers[i]();
			CHECK(before_lock == NULL && !sm.set.tx_inhibit);
			run(500);
			CHECK(tx_calls == 0);
			producers[i]();		// sent again with no release: the same press
			run(4 * RADIO_POLL_MS);
			CHECK(tx_calls == 0);
			burst_up();
			tx_calls = 0;
			producers[i]();		// a fresh one
			run(RADIO_POLL_MS);
			CHECK(tx_calls == 1);
			burst_up();
		}
	}
	rest();
}

// The queue had no room for a press for as long as its sender waits, and it is sent again without a release: it counts
// from the first time. Without an inhibit in between, the second one keys
static void test_sent_again(void)
{
	for (unsigned i = 0; i < sizeof(producers) / sizeof(producers[0]); i++) {
		for (unsigned c = 0; c < 4; c++) {
			burst_up();
			rest();
			if (c == 1) {
				inhibited();	// pressed under it
			}
			fill_queue();
			if (c == 2) {
				set_inhibit(true);	// ... behind the full queue
			}
			uint32_t t = now;
			producers[i]();
			CHECK(now - t == 50 && q_len == RADIO_QUEUE_LEN);
			if (c == 3) {
				set_inhibit(true);	// pressed before it
			}
			set_inhibit(false);
			run(4 * RADIO_POLL_MS);
			CHECK(tx_calls == 0 && !sm.set.tx_inhibit);
			producers[i]();
			run(4 * RADIO_POLL_MS);
			CHECK(tx_calls == (c == 0 ? 1u : 0u));
			burst_up();
			tx_calls = 0;
			producers[i]();
			run(RADIO_POLL_MS);
			CHECK(tx_calls == 1);
		}
	}
	burst_up();
	rest();
}

// ---- hotspot mode ----
#define HS_HZ	433500000u
static void hs_send(uint8_t command, const uint8_t *b, uint8_t len)
{
	(void)command;
	(void)b;
	(void)len;
}

// The engine runs the mode, as under a host: the radio leaves a mode no engine holds
static void hs_begin(void)
{
	rest();
	tx_ok = true;
	hotspot_init(&sim_modem, hs_send);
	hotspot_set_radio(&radio_hs_ops);
	CHECK(radio_hs_ops.press_mark == radio_press_mark);	// the engine tells calls from before a block by it
	hotspot_config(1, true, 0);
	hotspot_set_freq(HS_HZ, HS_HZ, 255);
	(void)hotspot_start(hal_millis());
	run(RADIO_POLL_MS);
	CHECK(hotspot_start(hal_millis()) && radio_hs_ops.active());
	run(4 * RADIO_POLL_MS);
	CHECK(sm.hotspot && sm.dmr_keyed && pa_on);	// armed: the modem keys the bursts
	tones = 0;
}

static void hs_end(void)
{
	sim.tx_active = false;
	hotspot_stop();
	run(4 * RADIO_POLL_MS);
	CHECK(!sm.hotspot && !pa_on);
	tx_ok = false;
	rest();
}

// The armed keying behind a full queue, the inhibit set and cleared before the radio task takes either: disarmed on the
// next pass, armed again once transmitting is allowed. A burst on the air ends first, and then it is disarmed
static unsigned armed_passes;
static void count_armed(void)
{
	receives++;
	armed_passes += pa_on && tx_block;
}

static void test_armed(void)
{
	hs_begin();
	fill_queue();
	set_inhibit(true);
	set_inhibit(false);
	armed_passes = 0;
	on_receive = count_armed;
	run(RADIO_POLL_MS);
	on_receive = NULL;
	CHECK(receives >= RADIO_QUEUE_LEN && armed_passes <= 1);	// the hook of the first comes before the disarm
	run(4 * RADIO_POLL_MS);
	CHECK(!sm.set.tx_inhibit && sm.dmr_keyed && pa_on);
	// The inhibit alone, and its clear
	set_inhibit(true);
	run(RADIO_POLL_MS);
	CHECK(!sm.dmr_keyed && !pa_on);
	set_inhibit(false);
	run(4 * RADIO_POLL_MS);
	CHECK(sm.dmr_keyed && pa_on);
	// On the air
	sim.tx_active = true;
	fill_queue();
	set_inhibit(true);
	set_inhibit(false);
	unsigned calls = tx_calls;
	receives = armed_passes = 0;
	on_receive = count_armed;
	run(RADIO_POLL_MS);
	on_receive = NULL;
	CHECK(armed_passes >= RADIO_QUEUE_LEN - 1u && pa_on && tx_calls == calls);
	sim.tx_active = false;
	run(4 * RADIO_POLL_MS);
	CHECK(sm.dmr_keyed && pa_on);
	hs_end();
}

// The CW ID the host asked for before the inhibit or under it, held up before the lock, before the queue or in it: not
// sent, and nothing waits for it any more. A fresh one is sent whole
static void test_cw_id(void)
{
	for (unsigned c = 0; c < 6; c++) {
		hs_begin();
		one_by_one = false;
		if (c == 4) {
			set_inhibit(true);
			run(RADIO_POLL_MS);
		}
		if (c == 0) {
			before_lock = on_and_off;
		} else if (c == 1 || c == 2 || c == 4) {
			hold_next = true;
		}
		unsigned calls = tx_calls;
		bool taken = radio_hs_ops.cw_id("W1AW", 4);
		CHECK(taken && before_lock == NULL);
		before_lock = NULL;
		if (c == 1 || c == 3) {
			one_by_one = c == 1;
			on_and_off();
		} else if (c == 2) {
			on_and_off();
		} else if (c == 4) {
			only_off();
		}
		if (has_stopped) {
			CHECK(radio_hs_ops.cw_busy());
			admit();
		}
		run(500);
		if (c < 5) {
			CHECK(tones == 0 && !radio_hs_ops.cw_busy() && sm.dmr_keyed);
		} else {
			CHECK(tones > 0 && tx_calls > calls);
		}
		run(c < 5 ? 500 : 4000);
		CHECK(!radio_hs_ops.cw_busy());
		tones = 0;
		CHECK(radio_hs_ops.cw_id("W1AW", 4));
		run(4000);
		CHECK(tones == 14 && !radio_hs_ops.cw_busy() && sm.dmr_keyed && pa_on);	// the set-up tone, then .-- .---- .- .--
		hs_end();
	}
}

// The inhibit changed several times behind waiting requests, with a press between any two of the changes and none taken in
// yet: the last one counts, and the press is refused by any that came after it or was in force
static void test_inhibit_changes(void)
{
	for (unsigned bits = 0; bits < 64; bits++) {
		for (unsigned press = 0; press <= 5; press++) {
			bool start_on = (bits & 1u) != 0, on = start_on, any = start_on;
			rest();
			if (start_on) {
				inhibited();
			}
			while (q_len < RADIO_QUEUE_LEN - 6u) {	// room for the press and the wakes
				radio_req_monitor(false);
			}
			for (unsigned i = 0; i <= 5; i++) {
				if (i == press) {
					radio_req_ptt_remote(true);
				}
				if (i < 5) {
					on = ((bits >> (i + 1u)) & 1u) != 0;
					any = any || on;
					set_inhibit(on);
				}
			}
			run(500);
			CHECK(sm.set.tx_inhibit == on);
			CHECK(any ? refused() : tx_calls == 1);
			if (on) {
				set_inhibit(false);
				run(4 * RADIO_POLL_MS);
				CHECK(any && refused());
			}
			CHECK(fresh_press());
		}
	}
}

// A sender stopped over more blocks than an 8-bit count holds is still refused, and nothing is left behind after it
static void test_stopped_over_blocks(void)
{
	static const uint16_t counts[] = { 1, 2, 253, 254, 255, 256, 257, 258, 510, 512 };
	for (unsigned i = 0; i < sizeof(counts) / sizeof(counts[0]); i++) {
		rest();
		hold_next = true;
		radio_req_ptt_remote(true);
		for (unsigned n = 0; n < counts[i]; n++) {
			set_inhibit(true);
			run(RADIO_POLL_MS);
			set_inhibit(false);
			run(RADIO_POLL_MS);
		}
		CHECK(!sm.set.tx_inhibit);
		admit();
		run(RADIO_POLL_MS);
		CHECK(refused());
		CHECK(fresh_press());
	}
}

// A transmission already on the air goes on over an inhibit that comes and goes, as before, and its release ends it
static void test_on_air(void)
{
	for (unsigned c = 0; c < 3; c++) {
		rest();
		tx_ok = true;
		radio_req_ptt_remote(true);
		run(RADIO_POLL_MS);
		CHECK(tx_calls == 1 && sm.view.state == RS_TX);
		if (c > 0) {
			fill_queue();
			set_inhibit(true);
			run(RADIO_POLL_MS);
			CHECK(sm.view.state == RS_TX);
		}
		if (c > 1) {
			fill_queue();
			set_inhibit(false);
			run(RADIO_POLL_MS);
			CHECK(sm.view.state == RS_TX);
		}
		// The release, also behind a stopped press that is let in after it
		hold_next = true;
		radio_req_ptt_remote(true);
		radio_req_ptt_remote(false);
		run(4 * RADIO_POLL_MS);
		CHECK(sm.view.state != RS_TX);
		tx_calls = 0;
		admit();
		run(4 * RADIO_POLL_MS);
		CHECK(c == 0 ? tx_calls == 1 : refused());	// the same press as the one before the inhibit
		tx_ok = false;
		rest();
	}
}

// The queue doesn't run empty for 200 ms: the change is in force, shown and in the settings record all the same, once
// the requests that were waiting are done
static uint32_t refill_until;
static bool refill_late;
static void refill(void)
{
	now += 5;
	if ((int32_t)(now - refill_until) < 0) {
		radio_req_monitor(false);
	}
	if (++receives > RADIO_QUEUE_LEN + 1u) {
		settings_t st;
		settings_read(&st);
		if (sm.set.tot_s != 240 || shared_settings.tot_s != 240 || st.rs_tot_s != 240) {
			refill_late = true;
		}
	}
}

static void test_refill(void)
{
	receives = 0;
	fill_queue();
	menu_set(UI_SET_TOT_S, 240);
	refill_until = now + 200;
	on_receive = refill;
	run(RADIO_POLL_MS);
	on_receive = NULL;
	CHECK(receives > 2u * RADIO_QUEUE_LEN && !refill_late);
	CHECK(settings_flush());
	boot();
	CHECK(sm.set.tot_s == 240 && ui_svc_setting_get(UI_SET_TOT_S) == 240);
}

int main(void)
{
	static uint8_t cal[0x200];
	static settings_t before, after;
	settings_t st;

	sim_flash_create(0x40000u, &map);
	for (unsigned i = 0; i < sizeof(cal); i++) {
		cal[i] = sim_flash_data[map.calibration_addr + i] = (uint8_t)(i * 7u + 1u);
	}
	boot();
	// Values of the protocols' own settings and of the calibration kept in the settings, to find again below
	settings_t *own = settings_begin();
	own->p25_marker = SETTINGS_P25_MARKER;
	own->p25_nac = 0x2A5;
	own->p25_tg = 1201;
	own->ysf_vfo = SETTINGS_YSF_NARROW;
	own->ref_trim_ppb = -340;
	settings_end(now);
	radio_req_monitor(false);	// a request notes where the radio is (the VFO: the codeplug is empty)
	menu_set(UI_SET_TOT_S, 60);	// with room in the queue; the first change stores the radio core's defaults too
	run(RADIO_POLL_MS);
	CHECK(sm.set.tot_s == 60);
	CHECK(settings_flush());
	boot();
	others(&before);

	// Behind a full queue: in force after one pass, saved once the settings rest, there after a restart
	fill_queue();
	menu_set(UI_SET_TOT_S, 90);
	run(RADIO_POLL_MS);
	CHECK(sm.set.tot_s == 90);
	settings_poll(now);
	now += SETTINGS_SAVE_DELAY_MS;
	settings_poll(now);
	boot();
	settings_read(&st);
	CHECK(st.rs_tot_s == 90 && sm.set.tot_s == 90 && ui_svc_setting_get(UI_SET_TOT_S) == 90);

	// Several changes behind a full queue, of one row and of another: the last of each, saved at once as a power off does
	fill_queue();
	menu_set(UI_SET_TOT_S, 120);
	menu_set(UI_SET_BACKLIGHT_S, 15);
	menu_set(UI_SET_TOT_S, 150);
	run(RADIO_POLL_MS);
	CHECK(sm.set.tot_s == 150 && sm.set.backlight_dim_s == 15);
	CHECK(settings_flush());
	boot();
	CHECK(ui_svc_setting_get(UI_SET_TOT_S) == 150 && ui_svc_setting_get(UI_SET_BACKLIGHT_S) == 15);

	test_refill();
	CHECK(tx_calls == 0);
	test_ptt_order();
	test_stopped_ptt();
	test_clear_after_edit();
	test_producers();
	test_inhibit_changes();
	test_stopped_over_blocks();
	test_on_air();
	test_stopped_before_lock();
	test_sent_again();
	test_armed();
	test_cw_id();
	rest();

	// Changes over several passes, the queue full at each: none lost, none put back
	for (int32_t v = 30; v <= 300; v += 30) {
		fill_queue();
		menu_set(UI_SET_TOT_S, v);
		run(RADIO_POLL_MS);
		CHECK(sm.set.tot_s == v && ui_svc_setting_get(UI_SET_TOT_S) == v);
	}
	CHECK(settings_flush());
	boot();
	CHECK(ui_svc_setting_get(UI_SET_TOT_S) == 300 && ui_svc_setting_get(UI_SET_BACKLIGHT_S) == 15);

	CHECK(tx_calls == 0);

	// Nothing else moved: the other saved settings (the protocols' own and the reference trim) and the calibration area
	others(&after);
	for (size_t i = 0; i < sizeof(before); i++) {
		if (((const uint8_t *)&before)[i] != ((const uint8_t *)&after)[i]) {
			printf("FAIL: settings_t byte %zu changed\n", i);
			fails++;
		}
	}
	CHECK(after.p25_nac == 0x2A5 && after.p25_tg == 1201 && after.ysf_vfo == SETTINGS_YSF_NARROW &&
	      after.ref_trim_ppb == -340);
	CHECK(memcmp(&sim_flash_data[map.calibration_addr], cal, sizeof(cal)) == 0);

	printf("radioTaskStoreTest: %s\n", fails == 0 ? "passed" : "FAILED");
	return fails != 0;
}
