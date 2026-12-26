// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// The radio core's task (core/radio/radio_task.c) with the RTOS stubbed and a recorder in place of the state machine:
// how settings and requests from other tasks reach it, also when the request queue is full
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../../core/radio/radio_task.c"

static int fails;
#define CHECK(c)	do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static const hal_radio_t no_radio;
const board_t board = { .name = "test", .radio = &no_radio };
radio_roam_detail_t radio_roamd;
radio_t3_view_t radio_t3v;

// The clock and the scheduler: the radio task runs from run() until its wait would pass run_until
static uint32_t now, run_until;
static jmp_buf done;
static void (*task_fn)(void *);

uint32_t hal_millis(void) { return now; }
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

// The locks: never taken twice, never given back unheld
static int held;
static void unlocked(void);
SemaphoreHandle_t xSemaphoreCreateMutex(void) { return &held; }
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait)
{
	CHECK(held == 0);
	held++;
	return pdTRUE;
}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s)
{
	CHECK(held == 1);
	held--;
	unlocked();
	return pdTRUE;
}

// The request queue. A sender that finds it full waits in vain (the radio task doesn't run meanwhile), or, with
// on_blocked set, until the test gives it a slot
static radio_req_t q[RADIO_QUEUE_LEN];
static unsigned q_len;
static uint32_t waited;
// Another task's work while the radio task runs: called as each request leaves the queue (its slot is free by then), and
// as a pass finds the queue empty, before the task acts on that. When the radio task holds the lock at that moment, a
// task that needs the lock runs as it is given back
static void (*on_receive)(void);
static void (*on_empty)(void);
static void (*at_unlock)(void);
static void other_task(void (*fn)(void))
{
	if (fn == NULL) {
		return;
	}
	if (held != 0) {
		at_unlock = fn;
	} else {
		fn();
	}
}
static void unlocked(void)
{
	void (*fn)(void) = at_unlock;
	at_unlock = NULL;
	if (fn != NULL) {
		fn();
	}
}
// A sender stopped in xQueueSend with its request made: before it looks at the queue (hold_next: preempted there), or
// waiting for room (on_blocked: what other tasks do meanwhile). It is let in by admit(), as the kernel does: a freed slot
// goes to whichever sender gets to it first
static bool hold_next;
static void (*on_blocked)(void);
static radio_req_t stopped;
static bool has_stopped;
QueueHandle_t xQueueCreate(UBaseType_t len, UBaseType_t size)
{
	CHECK(len == RADIO_QUEUE_LEN && size == sizeof(q[0]));
	return q;
}
static void admit(void)
{
	CHECK(has_stopped && q_len < RADIO_QUEUE_LEN);
	q[q_len++] = stopped;
	has_stopped = false;
}
BaseType_t xQueueSend(QueueHandle_t h, const void *item, TickType_t wait)
{
	CHECK(wait == 0 || held == 0);		// nobody waits for room with the lock
	if (hold_next || (q_len == RADIO_QUEUE_LEN && wait > 0 && on_blocked != NULL)) {
		void (*fn)(void) = hold_next ? NULL : on_blocked;
		hold_next = false;
		on_blocked = NULL;
		CHECK(!has_stopped);
		stopped = *(const radio_req_t *)item;
		has_stopped = true;
		if (fn != NULL) {
			fn();
		}
		return pdTRUE;		// what the sender sees once admit() has let it in
	}
	if (q_len == RADIO_QUEUE_LEN) {
		now += wait;
		waited += wait;
		return 0;
	}
	q[q_len++] = *(const radio_req_t *)item;
	return pdTRUE;
}
// The wait of the radio task on an empty queue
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
BaseType_t xQueueReceive(QueueHandle_t h, void *item, TickType_t wait)
{
	CHECK(wait == 0 || held == 0);
	if (q_len > 0) {
		*(radio_req_t *)item = q[0];
		memmove(&q[0], &q[1], --q_len * sizeof(q[0]));
		other_task(on_receive);
		return pdTRUE;
	}
	if (wait == 0 && on_empty != NULL) {
		other_task(on_empty);
		return 0;
	}
	idle(wait);
	return 0;
}
UBaseType_t uxQueueMessagesWaiting(QueueHandle_t h) { return q_len; }
UBaseType_t uxQueueSpacesAvailable(QueueHandle_t h) { return RADIO_QUEUE_LEN - q_len; }

// The state machine: what reached it, in order ('S' settings, 'P' a power request, 'Q' a squelch one). It holds one
// field (backlight_dim_s) to 100 at most, so the settings in force can be told from the ones sent
static char order[128];
static unsigned applied;
static uint16_t applied_dim;
static void note(char c)
{
	size_t n = strlen(order);
	if (n + 1 < sizeof(order)) {
		order[n] = c;
		order[n + 1] = 0;
	}
}
void radio_settings_default(radio_settings_t *s) { memset(s, 0, sizeof(*s)); }
void radio_sm_init(radio_sm_t *m, uint32_t now_ms) { memset(m, 0, sizeof(*m)); }
static uint8_t last_type, last_press;
static uint32_t last_arg2;
void radio_sm_request(radio_sm_t *m, const radio_req_t *req, uint32_t now_ms)
{
	last_type = req->type;
	last_press = req->press;
	last_arg2 = req->arg2;
	if (req->type == RREQ_POWER) {
		note('P');
	} else if (req->type == RREQ_SQUELCH) {
		note('Q');
	}
}
void radio_sm_set_settings(radio_sm_t *m, const radio_settings_t *s, uint32_t now_ms)
{
	applied++;
	applied_dim = s->backlight_dim_s;
	m->set = *s;
	if (m->set.backlight_dim_s > 100) {
		m->set.backlight_dim_s = 100;
	}
	note('S');
}
void radio_sm_tx_block(bool on) {}
static volatile uint32_t press_mark = 1;
void radio_sm_press_mark(uint32_t mark) { press_mark = mark; }
uint32_t radio_press_mark(void) { return press_mark; }
void radio_sm_tx_blocked(radio_sm_t *m, uint32_t now_ms) {}
void radio_sm_tx_unblocked(radio_sm_t *m, uint32_t now_ms) { note('U'); }
static uint8_t on_air;
uint8_t radio_sm_keys_on_air(const radio_sm_t *m) { return on_air; }
void radio_sm_poll(radio_sm_t *m, uint32_t now_ms) {}
void radio_sm_tick(radio_sm_t *m, uint32_t now_ms) {}
void radio_sm_shown_view(const radio_sm_t *m, radio_view_t *v) { *v = m->view; }
void radio_sm_t3_brief(radio_sm_t *m) {}
void radio_t3_dial_args(const char *digits, uint32_t w[2]) { w[0] = w[1] = 0; }
radio_vfo_copy_t radio_vfo_copy_check(const radio_view_t *v) { return (radio_vfo_copy_t)0; }
uint8_t batt_backlight_pct(uint8_t brightness, uint16_t dim_s, uint16_t off_s, uint32_t idle_ms, uint8_t level) { return 0; }
void beep_tone_run(uint32_t now_ms) {}
int32_t beep_tone_wait(uint32_t now_ms) { return -1; }
void dmr_call_set_wake(void (*fn)(void)) {}
void dmr_call_set_wake_listen(void (*fn)(bool listen)) {}
void dmrDataServiceSetLock(void (*lock)(void), void (*unlock)(void)) {}
void dmr_emergency_set_lock(void (*lock)(void), void (*unlock)(void)) {}
void position_set_lock(void (*lock)(void), void (*unlock)(void)) {}
void zone_edit_settle(void) {}
uint32_t radio_sm_selected_vfo_memory(const radio_sm_t *m, radio_vfo_memory_t *out) { memset(out, 0, sizeof(*out)); return 0; }
bool radio_ysf_wx_arm(uint8_t cmd, uint32_t arg, const char *text) { return true; }

static void start(void)
{
	order[0] = 0;
	applied = 0;
	waited = 0;
}

static void send_dim(uint16_t dim_s)
{
	radio_settings_t s;
	radio_get_settings(&s);
	s.backlight_dim_s = dim_s;
	radio_set_settings(&s);
}

static uint16_t dim(void)
{
	radio_settings_t s;
	radio_get_settings(&s);
	return s.backlight_dim_s;
}

static uint32_t dropped(void)
{
	uint32_t h, d;
	radio_req_stats(&h, &d);
	return d;
}

static void fill_queue(void)
{
	while (q_len < RADIO_QUEUE_LEN) {
		radio_req_power(1);
	}
}

// Requests and settings from other tasks while the radio task empties the queue
static unsigned receives;
static uint32_t refill_until;
static bool published_late;

static void squelch_once(void)
{
	if (++receives == 1) {
		radio_req_squelch(1);
	}
}

// One new request for each one handled, 5 ms apart: the queue doesn't run empty before refill_until. At receive number
// settings_at the settings are sent, with the queue full again; the requests before them are power requests
static unsigned settings_at;
static void refill(void)
{
	receives++;
	now += 5;
	if (receives <= settings_at) {
		radio_req_power(1);
		if (receives == settings_at) {
			CHECK(q_len == RADIO_QUEUE_LEN);
			send_dim(200);
		}
	} else if ((int32_t)(now - refill_until) < 0) {
		radio_req_squelch(1);
	}
	if (applied != 0 && settings_published != settings_sent) {
		published_late = true;
	}
}

static void request_and_settings(void)
{
	on_empty = NULL;
	radio_req_power(1);
	send_dim(200);
}

// order is `p` power requests, the settings, then `q` squelch requests at least, and nothing else
static bool in_place(unsigned p, unsigned q_min)
{
	size_t n = strspn(order, "P");
	if (n != p || order[n] != 'S') {
		return false;
	}
	size_t m = strspn(&order[n + 1], "Q");
	return m >= q_min && order[n + 1 + m] == 0;
}

// The settings keep their place whether or not their own request found room
static void test_place(void)
{
	// A request posted as the first slot gets free comes after settings sent before it: queue full, then one slot free
	for (unsigned room = 0; room < 2; room++) {
		start();
		receives = 0;
		while (q_len < RADIO_QUEUE_LEN - room) {
			radio_req_power(1);
		}
		send_dim(200);
		on_receive = squelch_once;
		run(RADIO_POLL_MS);
		on_receive = NULL;
		CHECK(in_place(RADIO_QUEUE_LEN - room, 1));
		CHECK(applied == 1);
	}

	// A queue that never runs empty for 200 ms: applied after the requests that were waiting, and published by the
	// next request. Sent before the drain, then in the middle of it
	for (settings_at = 0; settings_at <= 5; settings_at += 5) {
		start();
		receives = 0;
		published_late = false;
		refill_until = now + 200;
		fill_queue();
		if (settings_at == 0) {
			send_dim(200);
		}
		on_receive = refill;
		run(RADIO_POLL_MS);
		on_receive = NULL;
		CHECK(in_place(RADIO_QUEUE_LEN + settings_at, 20));
		CHECK(applied == 1 && !published_late && dim() == 100);
	}

	// A request and then settings sent just as a pass found the queue empty: the request is still first
	start();
	on_empty = request_and_settings;
	radio_req_power(1);
	run(2 * RADIO_POLL_MS);
	on_empty = NULL;
	CHECK(at_unlock == NULL);
	CHECK(strcmp(order, "PPS") == 0);

	// Many changes (more than an 8-bit count holds), each in its place and applied once, with room and without
	for (unsigned i = 0; i < 600; i++) {
		start();
		receives = 0;
		if (i & 1u) {
			fill_queue();
		} else {
			radio_req_power(1);
		}
		send_dim((uint16_t)(i % 100u));
		on_receive = squelch_once;
		run(RADIO_POLL_MS);
		on_receive = NULL;
		CHECK(in_place((i & 1u) ? RADIO_QUEUE_LEN : 1, 1));
		CHECK(applied == 1 && dim() == i % 100u);
	}
}

// A sender's request has its place when the queue lets it in, not when the sender made it or began to wait. The senders
// below are stopped in between, and the settings change is sent meanwhile
static void change(void) { send_dim(200); }
static void power_waiting(void) { post(RREQ_POWER, 1, pdMS_TO_TICKS(50)); }

static void newer_then_stopped(void)
{
	receives++;
	if (receives == 1) {
		radio_req_squelch(1);
	} else if (receives == 2) {
		admit();
	}
}

static void stopped_then_newer(void)
{
	receives++;
	if (receives == 1) {
		admit();
	} else if (receives == 2) {
		radio_req_squelch(1);
	}
}

static void check_order(const char *what, unsigned p, const char *rest)
{
	size_t n = strspn(order, "P");
	if (n != p || strcmp(&order[n], rest) != 0) {
		printf("FAIL %s: %s, not %u x P then %s\n", what, order, p, rest);
		fails++;
	}
}

static void test_admission(void)
{
	// The sender waits for room (it found the queue full) or was preempted before it looked, the change is sent, and
	// the first freed slot goes to a newer request or to the stopped one
	for (unsigned c = 0; c < 4; c++) {
		start();
		receives = 0;
		if (c & 1u) {
			hold_next = true;
			power_waiting();
			fill_queue();
			change();
		} else {
			fill_queue();
			on_blocked = change;
			power_waiting();
		}
		CHECK(has_stopped && q_len == RADIO_QUEUE_LEN);
		on_receive = (c & 2u) ? stopped_then_newer : newer_then_stopped;
		run(RADIO_POLL_MS);
		on_receive = NULL;
		CHECK(!has_stopped && applied == 1 && waited == 0);
		check_order((c & 1u) ? "preempted sender" : "blocked sender", RADIO_QUEUE_LEN, (c & 2u) ? "SPQ" : "SQP");
	}

	// Stopped before the change, but let in before it with a slot to spare: the request is first
	start();
	hold_next = true;
	radio_req_power(1);
	radio_req_power(1);
	admit();
	change();
	radio_req_squelch(1);
	run(RADIO_POLL_MS);
	check_order("let in before the change", 2, "SQ");

	// A sender stopped while 254 to 258 changes are taken in: let in together with a fresh request, then a change. Both
	// were in the queue first
	for (unsigned n = 254; n <= 258; n++) {
		start();
		hold_next = true;
		radio_req_power(1);
		for (unsigned i = 0; i < n; i++) {
			send_dim((uint16_t)(i % 100u));
			run(RADIO_POLL_MS);
		}
		CHECK(applied == n);
		start();
		admit();
		radio_req_squelch(1);
		change();
		run(RADIO_POLL_MS);
		check_order("stopped over many changes", 1, "QS");
		// The same with the change already waiting as the stopped sender comes in
		hold_next = true;
		radio_req_power(1);
		start();
		radio_req_squelch(1);
		change();
		admit();
		run(RADIO_POLL_MS);
		check_order("let in after the change", 0, "QSP");
	}

	// The number of requests ahead, with every fill of the queue: a change between any two requests, and a second change
	// that keeps the place of the first
	for (unsigned before = 0; before < RADIO_QUEUE_LEN; before++) {
		for (unsigned after = 1; before + after < RADIO_QUEUE_LEN; after++) {
			start();
			for (unsigned i = 0; i < before; i++) {
				radio_req_power(1);
			}
			send_dim(10);
			for (unsigned i = 0; i < after; i++) {
				radio_req_squelch(1);
			}
			send_dim(20);
			run(RADIO_POLL_MS);
			CHECK(in_place(before, after) && applied == 1 && dim() == 20);
		}
	}
}

// The mark a request reaches the state machine with
static uint8_t mark_of(uint8_t type, int32_t arg, bool inhibit)
{
	radio_settings_t s;
	radio_get_settings(&s);
	s.tx_inhibit = inhibit;
	radio_set_settings(&s);
	run(RADIO_POLL_MS);
	last_type = RREQ_COUNT;
	post(type, arg, 0);
	run(RADIO_POLL_MS);
	CHECK(last_type == type);
	return last_press;
}

// Every request that starts a transmission is marked when made under the inhibit; a release and the others never are.
// The block is off again, and no press is left counted, once all is taken in
static void test_marks(void)
{
	static const uint8_t keyed[] = { RREQ_PTT, RREQ_TONE_BURST, RREQ_TONE_BURST_KEY, RREQ_AIR_TX };
	for (unsigned i = 0; i < sizeof(keyed); i++) {
		CHECK(mark_of(keyed[i], 1, true) == RADIO_PRESS_REFUSED);
		CHECK(mark_of(keyed[i], 0, true) == 0);
		CHECK(mark_of(keyed[i], 1, false) == 0);
	}
	CHECK(mark_of(RREQ_YSF_WX, 0, true) == RADIO_PRESS_REFUSED);
	CHECK(mark_of(RREQ_YSF_WX, 0, false) == 0);
	CHECK(mark_of(RREQ_MONITOR, 1, true) == 0);
	CHECK(mark_of(RREQ_POWER, 1, true) == 0);

	// A press the full queue refuses isn't counted
	fill_queue();
	radio_req_ptt(true);
	CHECK(tx_presses == 0);
	CHECK(mark_of(RREQ_PTT, 1, false) == 0);
	CHECK(!tx_block && !tx_lift && tx_presses == 0);

	// The inhibit turned on by the radio task itself (a reload) refuses a press from before it, though it is off again
	hold_next = true;
	radio_req_ptt(true);
	sm.set.tx_inhibit = true;
	publish();
	sm.set.tx_inhibit = false;
	publish();
	admit();
	run(RADIO_POLL_MS);
	CHECK(last_type == RREQ_PTT && last_press == RADIO_PRESS_REFUSED);
	CHECK(mark_of(RREQ_PTT, 1, false) == 0);

	// One source's press from before the inhibit, still held, doesn't refuse another's. Each says whose it is
	static const radio_press_source_t sources[] = { RADIO_PRESS_KEY, RADIO_PRESS_NET, RADIO_PRESS_AUDIO };
	for (unsigned i = 0; i < 9; i++) {
		radio_press_source_t a = sources[i / 3], b = sources[i % 3];
		if (a == b) {
			continue;
		}
		for (unsigned k = 0; k < 3; k++) {
			radio_req_press(sources[k], false, 0);
		}
		uint32_t before = radio_press_mark();
		(void)mark_of(RREQ_MONITOR, 1, true);
		(void)mark_of(RREQ_MONITOR, 1, false);
		radio_req_press(a, true, before);
		run(RADIO_POLL_MS);
		CHECK(last_type == RREQ_PTT && last_press == RADIO_PRESS_REFUSED && RADIO_PTT_SOURCE(last_arg2) == a);
		radio_req_press(b, true, radio_press_mark());
		run(RADIO_POLL_MS);
		CHECK(last_type == RREQ_PTT && last_press == 0 && RADIO_PTT_SOURCE(last_arg2) == b);
		radio_req_press(a, true, radio_press_mark());
		run(RADIO_POLL_MS);
		CHECK(last_press == RADIO_PRESS_REFUSED);
	}
	on_air = 1u << RADIO_PRESS_KEY;
	publish();
	CHECK(radio_press_on_air(RADIO_PRESS_KEY) && !radio_press_on_air(RADIO_PRESS_BURST_KEY));
	on_air = 0;
	publish();
	CHECK(!radio_press_on_air(RADIO_PRESS_KEY));
}

int main(void)
{
	radio_core_start();
	CHECK(task_fn != NULL);

	// With room in the queue: applied once, in its place among the requests; read back as sent, then as in force
	start();
	radio_req_power(1);
	send_dim(200);
	radio_req_power(1);
	CHECK(dim() == 200);
	run(RADIO_POLL_MS);
	CHECK(applied == 1 && strcmp(order, "PSP") == 0);
	CHECK(dim() == 100);

	// A full queue doesn't lose them: applied within one poll period, and what a read returns is what is in force
	start();
	while (q_len < RADIO_QUEUE_LEN) {
		radio_req_power(1);
	}
	uint32_t lost = dropped();
	send_dim(300);
	CHECK(dim() == 300);
	run(RADIO_POLL_MS);
	CHECK(applied == 1 && applied_dim == 300);
	CHECK(dim() == 100);
	CHECK(waited == 0 && dropped() == lost);	// nothing was lost, so nobody waits and nothing is counted

	// Two changes behind a full queue: both callers' fields, applied together
	start();
	while (q_len < RADIO_QUEUE_LEN) {
		radio_req_power(1);
	}
	send_dim(40);
	radio_settings_t s;
	radio_get_settings(&s);
	s.backlight_off_s = 70;
	radio_set_settings(&s);
	run(RADIO_POLL_MS);
	radio_get_settings(&s);
	CHECK(applied == 1 && s.backlight_dim_s == 40 && s.backlight_off_s == 70);

	// A protocol's own settings stay requests of their own: in the queue with their fields, not among the radio's
	// settings; with no room the sender waits 50 ms and the loss is counted, as before
	start();
	const radio_p25_settings_t p25 = { 0 };
	const radio_nxdn_settings_t nxdn = { 0 };
	const radio_ysf_settings_t ysf = { 0 };
	radio_req_p25_settings(&p25, 7, 1);
	radio_req_nxdn_settings(&nxdn, 8, 2);
	radio_req_ysf_settings(&ysf, 9, 3);
	CHECK(q_len == 3 && waited == 0);
	CHECK(q[0].type == RREQ_P25_SET && q[0].arg2 == 7 && q[0].arg == 1);
	CHECK(q[1].type == RREQ_NXDN_SET && q[1].arg2 == 8 && q[1].arg == 2);
	CHECK(q[2].type == RREQ_YSF_SET && q[2].arg2 == 9 && q[2].arg == 3);
	while (q_len < RADIO_QUEUE_LEN) {
		radio_req_power(1);
	}
	lost = dropped();
	radio_req_p25_settings(&p25, 7, 1);
	radio_req_nxdn_settings(&nxdn, 8, 2);
	radio_req_ysf_settings(&ysf, 9, 3);
	CHECK(waited == 150 && dropped() == lost + 3);
	run(RADIO_POLL_MS);
	CHECK(applied == 0);

	test_place();
	test_admission();
	test_marks();

	// Nothing new: nothing applied again
	start();
	run(10 * RADIO_POLL_MS);
	CHECK(applied == 0);

	printf("radioTaskTest: %s\n", fails == 0 ? "passed" : "FAILED");
	return fails != 0;
}
