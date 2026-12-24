// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The calibration menu and computer sessions keep each other out (docs/spec/ui.md 2.8): hostlink_computer_session, which
// the menu asks before it opens, and radio_pa_menu_wanted, which every start of a session asks. The real host link
// dispatch and fast codeplug protocol run on a simulated flash, with the satellite store; the menu's side is set by hand, and the open-firmware CPS,
// the hotspot, the TNC and PPP are stand-ins that only take their bytes
#include <stdio.h>
#include <string.h>
void vTaskDelay(unsigned long ticks);
void vTaskDelete(void *task);
#include "../../core/hostlink/hostlink.c"
#include "cps/cps_fast.h"
#include "codeplug/codeplug.h"
#include "storage/storage.h"
#include "debuglink/debuglink.h"
#include "satellite/channels.h"
#include "satellite/store.h"
#include "debuglink/debuglink_proto.h"
#include "sim/sim_flash.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

// ---- the menu's side ----

static bool menu;		// the calibration menu holds the radio
static int menu_opens_in;	// > 0: it opens at this question (while BEGIN waits for the flash)
bool radio_pa_menu_wanted(void)
{
	if (menu_opens_in > 0 && --menu_opens_in == 0)
		menu = true;
	return menu;
}

// ---- the rest of the radio ----

static uint32_t now = 100000;
uint32_t hal_millis(void) { return now; }
void hal_delay_ms(uint32_t ms) { now += ms; }
static bool begin_watch;	// the next storage_lock is a satellite BEGIN's: what the menu would see while it waits
static int begin_session;
void storage_lock(void)
{
	if (begin_watch) {
		begin_watch = false;
		begin_session = hostlink_computer_session();
	}
}
void storage_unlock(void) {}
void storage_quick_lock(void) {}
void storage_quick_unlock(void) {}
void vTaskDelay(unsigned long ticks) { (void)ticks; }
void vTaskDelete(void *task) { (void)task; }
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *t)
{
	(void)fn; (void)name; (void)stack; (void)arg; (void)prio; (void)t;
	return pdTRUE;
}
#if CONFIG_DLOG
void dlog(const char *fmt, ...) { (void)fmt; }
#endif
uint32_t watchdog_rest_ms(uint32_t now_ms) { (void)now_ms; return 0; }
void watchdog_task_pass(uint32_t now_ms) { (void)now_ms; }
void debuglink_start(void) {}
void aprs_host_start(void) {}
void snmp_agent_init(void) {}
void snmp_agent_poll(uint32_t now_ms) { (void)now_ms; }
void hostlink_net_init(hostlink_net_serial_fn fn) { (void)fn; }
void hostlink_net_control_poll(void) {}
void hostlink_net_poll(uint32_t now_ms) { (void)now_ms; }
void hostlink_net_set_control(bool passthrough, uint32_t link_ip) { (void)passthrough; (void)link_ip; }
size_t hostlink_net_write(const uint8_t *buf, size_t len) { (void)buf; return len; }
void net_poll(uint32_t now_ms, bool up) { (void)now_ms; (void)up; }
bool net_tnc_taken(void) { return false; }
bool satellite_channels_sync_schedule(void) { return true; }
satellite_channels_sync_status_t satellite_channels_sync_status(void) { return SATELLITE_CHANNELS_SYNC_IDLE; }

static bool trial;
void hotspot_init(const hal_dmr_modem_t *modem, hotspot_send_fn send) { (void)modem; (void)send; }
void hotspot_set_guard(uint8_t cap, uint16_t key_s, uint8_t cool_s, uint8_t duty, uint16_t window)
{
	(void)cap; (void)key_s; (void)cool_s; (void)duty; (void)window;
}
void hotspot_sfr_init(void) {}
void mmdvm_init(const mmdvm_io_t *io) { (void)io; }
void mmdvm_send(uint8_t cmd, const uint8_t *payload, uint8_t len) { (void)cmd; (void)payload; (void)len; }
void mmdvm_framer_reset(mmdvm_framer_t *f) { memset(f, 0, sizeof(*f)); }
uint16_t mmdvm_framer_byte(mmdvm_framer_t *f, uint8_t b) { (void)f; (void)b; return 0; }
bool mmdvm_frame(const uint8_t *f, uint16_t len, uint32_t now_ms) { (void)f; (void)len; (void)now_ms; return true; }
void mmdvm_poll(uint32_t now_ms) { (void)now_ms; }
void mmdvm_trial_begin(void) { trial = true; }
bool mmdvm_in_trial(void) { return trial; }
void mmdvm_end(void) { trial = false; }
uint32_t mmdvm_last_frame_ms(void) { return 0; }

static bool ppp_up;
void hostlink_ppp_begin(bool active, uint32_t now_ms) { (void)active; (void)now_ms; ppp_up = true; }
size_t ppp_input(const uint8_t *buf, size_t len, uint32_t now_ms) { (void)buf; (void)now_ms; return len; }
bool ppp_running(void) { return ppp_up; }
void ppp_close(uint32_t now_ms) { (void)now_ms; ppp_up = false; }

// ---- the board: a port that swallows what it is sent, and a network personality ----

static size_t port_write(const uint8_t *buf, size_t len) { (void)buf; return len; }
static bool port_connected(void) { return true; }
static const hal_stream_t port_ops = { .connected = port_connected, .write = port_write };
static bool net_selected;
static bool net_select(bool network) { net_selected = network; return true; }
static bool net_is_selected(void) { return net_selected; }
static const hal_netif_t netif_ops = { .select = net_select, .selected = net_is_selected };
static const hal_flash_map_t map = {
	.settings_addr = 0x11000u, .settings_size = 0x8000u, .journal_addr = 0x19000u,
	.openfw_eeprom = 0, .openfw_flash = 0x20000u, .openfw_end = 0x1C0000u,
	.calibration_addr = 0x10000u, .calibration_size = 0x200u,
	.native_addr = 0x1C0000u, .native_size = 0x40000u,
	.staging_addr = 0x200000u, .staging_size = 0x40000u,
	.satellite_addr = 0x240000u, .satellite_size = 0x3000u,
};
static band_t bands[] = { { 136000000, 174000000, true }, { 400000000, 480000000, true } };
const board_t board = {
	.name = "test", .bands = bands, .band_count = 2, .power_count = 9, .flash = &sim_flash, .host_port = &port_ops,
	.netif = &netif_ops,
};

// ---- the computer's side ----

static uint8_t rep[DL_REPLY_MAX];

static uint8_t fast(const uint8_t *req, uint16_t len)
{
	memset(rep, 0xEE, sizeof(rep));
	cps_fast_cmd(req, len, rep, sizeof(rep), now);
	return rep[0];
}

static uint8_t fast_op(uint8_t op) { return fast(&op, 1); }

static uint8_t begin(uint8_t m)
{
	const uint8_t r[2] = { CPSF_OP_BEGIN, m };
	return fast(r, sizeof(r));
}

static uint8_t fast_state(void) { return fast_op(CPSF_OP_STATUS) == DL_ST_OK ? rep[1] : 0xFF; }

static bool blank_block(uint32_t addr)
{
	static uint8_t ff[4096];
	uint8_t r[12] = { CPSF_OP_BLOCK, (uint8_t)addr, (uint8_t)(addr >> 8), (uint8_t)(addr >> 16), 0, CPSF_FMT_BLANK, 0, 0 };

	memset(ff, 0xFF, sizeof(ff));
	uint32_t crc = storage_crc32(0, ff, sizeof(ff));
	for (int i = 0; i < 4; i++)
		r[8 + i] = (uint8_t)(crc >> (8 * i));
	return fast(r, sizeof(r)) == DL_ST_OK && fast_op(CPSF_OP_END) == DL_ST_OK;
}

// Bytes on the port, as the task's pass takes them, after a gap
static void port_in(const void *bytes, size_t len)
{
	const uint8_t *b = bytes;

	now += 100;
	size_t p = port_ppp(b, len, now);
	if (p < len)
		dispatch(b + p, len - p, now);
}

static size_t tnc_feed_n;
static bool tnc_claims(uint8_t b) { return b == 0xC0; }
static void tnc_feed(const uint8_t *buf, size_t len, uint32_t now_ms) { (void)buf; (void)now_ms; tnc_feed_n += len; }
static size_t tnc_output(uint8_t *buf, size_t max) { (void)buf; (void)max; return 0; }
static bool tnc_in_frame(void) { return false; }
static const hostlink_tnc_t tnc_ops = { .claims = tnc_claims, .feed = tnc_feed, .output = tnc_output, .in_frame = tnc_in_frame };

static size_t cps_n;
static void cps_feed(const uint8_t *buf, size_t len, uint32_t now_ms) { (void)buf; (void)now_ms; cps_n += len; }
static bool cps_starts(uint8_t b) { return b == 'C'; }

static const uint8_t cps_req[] = { 'C', 254, 0 };
static const uint8_t mmdvm_req[] = { 0xE0, 3, 0 };
static const uint8_t kiss_req[] = { 0xC0, 0, 'a', 0xC0 };
static const uint8_t ppp_req[] = { 0x7E, 0xFF, 0x03 };

static void test_fast(void)
{
	// None: the menu may open. Requests that change nothing are no session
	CHECK(!hostlink_computer_session());
	CHECK(fast_op(CPSF_OP_INFO) == DL_ST_OK && fast_state() == CPSF_ST_IDLE && !hostlink_computer_session());

	for (uint8_t m = CPSF_MODE_DIRECT; m <= CPSF_MODE_STAGED; m++) {
		CHECK(begin(m) == DL_ST_OK && hostlink_computer_session());
		CHECK(blank_block(0x3000) && hostlink_computer_session());
		CHECK(fast_op(CPSF_OP_ABORT) == DL_ST_OK && !hostlink_computer_session());

		// One whose client went away counts until it times out
		CHECK(begin(m) == DL_ST_OK);
		now += CPSF_SESSION_MS - 1u;
		cps_fast_tick(now);
		CHECK(hostlink_computer_session());
		now += 2u;
		cps_fast_tick(now);
		CHECK(!hostlink_computer_session());

		// To the end of its commit, which for a staged one outlasts the session
		CHECK(begin(m) == DL_ST_OK && blank_block(0x3000) && fast_op(CPSF_OP_COMMIT) == DL_ST_OK);
		int ticks = 0;
		for (; fast_state() == CPSF_ST_COMMITTING && ticks < 100; ticks++) {
			CHECK(hostlink_computer_session());
			cps_fast_tick(++now);
		}
		CHECK(fast_state() == CPSF_ST_DONE && !hostlink_computer_session());
		CHECK((ticks > 0) == (m == CPSF_MODE_STAGED));

		// While the menu is open none starts, nor one that asked just before it opened
		menu = true;
		CHECK(begin(m) == DL_ST_REFUSED && rep[1] == CPSF_R_STATE && fast_state() != CPSF_ST_OPEN);
		CHECK(!hostlink_computer_session());
		menu = false;
		menu_opens_in = 2;
		CHECK(begin(m) == DL_ST_REFUSED && rep[1] == CPSF_R_STATE && fast_state() != CPSF_ST_OPEN);
		CHECK(menu && !hostlink_computer_session());
		CHECK(fast_op(CPSF_OP_INFO) == DL_ST_OK);	// reading stays
		menu = false;
		CHECK(begin(m) == DL_ST_OK && fast_op(CPSF_OP_ABORT) == DL_ST_OK);
	}
}

// ---- satellite data over the debug link (docs/spec/satellite.md 6) ----

#define SAT_NAME	"ISS"
#define SAT_LINE1	"1 25544U 98067A   26315.50000000  .00016717  00000-0  00000-0 0  0007"
#define SAT_LINE2	"2 25544  51.6400  15.0000 0005000  20.0000  30.0000 15.50000000000016"
#define SAT_RECORD	(5u + 3u + 2u * 69u)

static uint8_t sat(const uint8_t *req, uint16_t len)
{
	memset(rep, 0xEE, sizeof(rep));
	debuglink_cmd_satellite(req, len, rep, sizeof(rep));
	return rep[0];
}

static uint32_t sat_crc;
static const uint8_t *sat_record(void)
{
	static uint8_t r[SAT_RECORD + 1u] = { 0xC8, 0x63, 0, 0, 3 };	// catalog number 25544
	memcpy(r + 5, SAT_NAME SAT_LINE1 SAT_LINE2, SAT_RECORD - 5u);
	sat_crc = storage_crc32(0, r, SAT_RECORD);
	return r;
}

static uint8_t sat_begin(uint8_t op)
{
	sat_record();
	const uint8_t r[9] = { op, 1, 0, SAT_RECORD, 0, (uint8_t)sat_crc, (uint8_t)(sat_crc >> 8), (uint8_t)(sat_crc >> 16),
			       (uint8_t)(sat_crc >> 24) };
	return sat(r, sizeof(r));
}

static uint16_t sat_id(void) { return (uint16_t)(rep[1] | rep[2] << 8); }	// from BEGIN's answer

static uint8_t sat_data(uint16_t id, uint16_t at)
{
	uint16_t n = (uint16_t)(SAT_RECORD - at > 59u ? 59u : SAT_RECORD - at);
	uint8_t r[64] = { DL_SAT_OP_DATA, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)at, (uint8_t)(at >> 8) };
	memcpy(r + 5, sat_record() + at, n);
	return sat(r, (uint16_t)(5u + n));
}

static uint8_t sat_commit(uint16_t id)
{
	const uint8_t r[7] = { DL_SAT_OP_COMMIT, (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)sat_crc, (uint8_t)(sat_crc >> 8),
			       (uint8_t)(sat_crc >> 16), (uint8_t)(sat_crc >> 24) };
	return sat(r, sizeof(r));
}

static uint8_t sat_abort(uint16_t id)
{
	const uint8_t r[3] = { DL_SAT_OP_ABORT, (uint8_t)id, (uint8_t)(id >> 8) };
	return sat(r, sizeof(r));
}

static const uint8_t sat_ops[] = { DL_SAT_OP_BEGIN, DL_SAT_OP_REPLACE_BEGIN };

// The transfer first: the menu, which asks hostlink_computer_session, stays closed until it is over
static void test_satellite_first(void)
{
	const uint8_t info = DL_SAT_OP_INFO;

	CHECK(sat(&info, 1) == DL_ST_OK && !hostlink_computer_session());	// reading is no session
	for (unsigned i = 0; i < sizeof(sat_ops); i++) {
		// Until its commit has written everything
		CHECK(sat_begin(sat_ops[i]) == DL_ST_OK && hostlink_computer_session());
		uint16_t id = sat_id();
		for (uint16_t at = 0; at < SAT_RECORD; at = (uint16_t)(at + 59u))
			CHECK(sat_data(id, at) == DL_ST_OK && hostlink_computer_session());
		CHECK(sat_commit(id) == DL_ST_OK && !hostlink_computer_session());
		CHECK(satellite_store_count() == 1);

		// Until its abort
		CHECK(sat_begin(sat_ops[i]) == DL_ST_OK && hostlink_computer_session());
		CHECK(sat_abort(sat_id()) == DL_ST_OK && !hostlink_computer_session());

		// Until its idle time-out, from its last operation. What comes later writes nothing
		CHECK(sat_begin(sat_ops[i]) == DL_ST_OK);
		id = sat_id();
		now += SATELLITE_STORE_TRANSFER_IDLE_MS - 1u;
		CHECK(hostlink_computer_session() && sat_data(id, 0) == DL_ST_OK);
		now += SATELLITE_STORE_TRANSFER_IDLE_MS - 1u;
		CHECK(hostlink_computer_session());
		now++;
		CHECK(!hostlink_computer_session());
		menu = true;
		CHECK(sat_data(id, 59) == DL_ST_REFUSED && sat_commit(id) == DL_ST_REFUSED && sat_abort(id) == DL_ST_REFUSED);
		CHECK(!hostlink_computer_session() && satellite_store_count() == 1);
		menu = false;

		// A refused one is none
		const uint8_t bad[9] = { sat_ops[i], 0 };
		CHECK(sat(bad, sizeof(bad)) == DL_ST_BAD_ARG && !hostlink_computer_session());
	}
	// While BEGIN waits for the flash, the menu sees it already
	begin_session = 0;
	begin_watch = true;
	CHECK(sat_begin(DL_SAT_OP_BEGIN) == DL_ST_OK && begin_session == 1);
	CHECK(sat_abort(sat_id()) == DL_ST_OK && !hostlink_computer_session());

	// A transfer left behind doesn't hold up a later write to the store
	const uint8_t set[6] = { DL_SAT_OP_PROFILE_SET, 1, 0xC8, 0x63, 0, 0 };
	CHECK(sat_begin(DL_SAT_OP_BEGIN) == DL_ST_OK && sat(set, sizeof(set)) == DL_ST_REFUSED);
	now += SATELLITE_STORE_TRANSFER_IDLE_MS;
	CHECK(sat(set, sizeof(set)) == DL_ST_OK && !hostlink_computer_session());
}

// The menu first: no transfer starts and nothing in the store changes; reading stays
static void test_satellite_menu_first(void)
{
	static uint8_t before[0x3000];
	static const uint8_t list[3] = { DL_SAT_OP_LIST, 0, 0 };
	static const uint8_t set[6] = { DL_SAT_OP_PROFILE_SET, 1, 0xBB, 0x6B, 0, 0 };
	static const uint8_t chunk[8] = { DL_SAT_OP_PROFILE_SET_CHUNK, 1, 0, 1, 0xBB, 0x6B, 0, 0 };
	const uint8_t info = DL_SAT_OP_INFO;

	memcpy(before, sim_flash_data + map.satellite_addr, sizeof(before));
	menu = true;
	for (unsigned i = 0; i < sizeof(sat_ops); i++)
		CHECK(sat_begin(sat_ops[i]) == DL_ST_BUSY && !hostlink_computer_session());
	CHECK(sat(set, sizeof(set)) == DL_ST_BUSY && sat(chunk, sizeof(chunk)) == DL_ST_BUSY);
	CHECK(memcmp(before, sim_flash_data + map.satellite_addr, sizeof(before)) == 0);
	CHECK(sat(&info, 1) == DL_ST_OK && sat(list, sizeof(list)) == DL_ST_OK && rep[1] == 1);
	menu = false;
	CHECK(sat_begin(DL_SAT_OP_REPLACE_BEGIN) == DL_ST_OK && sat_abort(sat_id()) == DL_ST_OK);
}

static void test_port(void)
{
	static const struct { const uint8_t *b; size_t len; hostlink_mode_t m; } req[] = {
		{ cps_req, sizeof(cps_req), HOSTLINK_CPS },
		{ mmdvm_req, sizeof(mmdvm_req), HOSTLINK_HOTSPOT },	// its trial already
		{ kiss_req, sizeof(kiss_req), HOSTLINK_TNC },
	};

	for (unsigned i = 0; i < sizeof(req) / sizeof(req[0]); i++) {
		menu = true;
		tnc_feed_n = cps_n = 0;
		port_in(req[i].b, req[i].len);
		CHECK(mode == HOSTLINK_IDLE && !trial && tnc_feed_n == 0 && cps_n == 0 && !hostlink_computer_session());
		menu = false;
		port_in(req[i].b, req[i].len);
		CHECK(mode == req[i].m && hostlink_computer_session());
		mmdvm_end();
		mode = HOSTLINK_IDLE;
		CHECK(!hostlink_computer_session());
	}

	menu = true;
	port_in(ppp_req, sizeof(ppp_req));
	CHECK(!ppp_on && !ppp_up && !hostlink_computer_session());
	menu = false;
	port_in(ppp_req, sizeof(ppp_req));
	CHECK(ppp_on && hostlink_computer_session());
	ppp_up = false;
	ppp_end();
	CHECK(!hostlink_computer_session());
}

static void test_asked_for(void)
{
	// A debug link client's hold, until let go or 60 s without a frame
	hostlink_side_hold(true, now);
	CHECK(hostlink_computer_session());
	hostlink_side_hold(false, now);
	CHECK(!hostlink_computer_session());
	hostlink_side_hold(true, now);
	now += HOSTLINK_SIDE_HOLD_MS;
	CHECK(!hostlink_computer_session());
	hostlink_side_hold(false, now);

	// The network personality and PPP, from the request on
	CHECK(hostlink_request_usb_network(true) && hostlink_computer_session());
	usb_switch_now();
	CHECK(net_selected && hostlink_computer_session());
	CHECK(hostlink_request_usb_network(false));
	usb_switch_now();
	CHECK(!net_selected && !hostlink_computer_session());
	hostlink_request_ppp(true);
	CHECK(hostlink_computer_session());
	ppp_switch_now(now);
	CHECK(ppp_on && hostlink_computer_session());
	ppp_up = false;
	ppp_end();
	CHECK(!hostlink_computer_session());
}

int main(void)
{
	sim_flash_create(0x400000u, &map);
	storage_init();
	cps_fast_resume();
	settings_init();
	codeplug_init();
	hostlink_set_cps_handler(cps_feed, NULL, cps_starts, NULL);
	hostlink_set_tnc(&tnc_ops);
	test_fast();
	test_satellite_first();
	test_satellite_menu_first();
	test_port();
	test_asked_for();
	printf("hostlinkSessionTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
