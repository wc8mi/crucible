// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Calibration is exclusive: while it is open (radio_pa_menu_wanted) the debug link answers "busy" to whatever starts a
// session, writes or transmits, through the real command switch, before the command itself is reached. Reading, letting
// go and a restart still work
#include <stdio.h>
#include <string.h>
#define board board_as_declared
#include "board.h"
#undef board
#include "hal_system.h"
#include "hal_time.h"
#include "codeplug/codeplug_kv.h"
#include "debuglink/debuglink.h"
#include "debuglink/debuglink_proto.h"
#include "debuglink/dl_frame.h"
#include "hostlink/hostlink.h"
#include "radio/radio.h"

static int failures, checks;
#define CHECK(cond) do { checks++; if (!(cond)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); failures++; } } while (0)

static bool menu;
bool radio_pa_menu_wanted(void) { return menu; }

static uint8_t *no_region(uint32_t *size) { *size = 0; return NULL; }
static bool no_enter(uint32_t entry) { (void)entry; return false; }
static const hal_system_t sys = { .stub_region = no_region, .enter_stub = no_enter };
extern board_t board;
board_t board = { .name = "test", .system = &sys };

static uint32_t now = 1234;
uint32_t hal_millis(void) { return now; }

static const hostlink_side_t *side;
void hostlink_set_side_protocol(const hostlink_side_t *s) { side = s; }
static int hold = -1, usb = -1, ppp = -1, kv_writes;
void hostlink_side_hold(bool on, uint32_t now_ms) { (void)now_ms; hold = on; }
bool hostlink_request_usb_network(bool network) { usb = network; return true; }
void hostlink_request_ppp(bool on) { ppp = on; }
int codeplug_kv_get(uint16_t key, void *value, uint16_t max) { (void)key; (void)value; (void)max; return 0; }
bool codeplug_kv_set(uint16_t key, const void *value, uint16_t len) { (void)key; (void)value; (void)len; kv_writes++; return true; }
bool codeplug_kv_remove(uint16_t key) { (void)key; kv_writes++; return true; }

// Every other command: which was reached, answering "ok"
static unsigned reached;
#define CMD(name) \
	size_t name(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap); \
	size_t name(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap) \
	{ (void)req; (void)len; (void)cap; reached++; out[0] = DL_ST_OK; return 3; }
CMD(debuglink_cmd_patune) CMD(debuglink_cmd_aprs) CMD(debuglink_cmd_audio_probe) CMD(debuglink_cmd_chip_reg)
CMD(debuglink_cmd_crash) CMD(debuglink_cmd_dmr_data) CMD(debuglink_cmd_hwopt) CMD(debuglink_cmd_iddb)
CMD(debuglink_cmd_rx2) CMD(debuglink_cmd_satellite) CMD(debuglink_cmd_snmp) CMD(debuglink_cmd_support)
CMD(debuglink_cmd_t3) CMD(debuglink_cmd_watchdog)
size_t cps_fast_cmd(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap, uint32_t now_ms);
size_t cps_fast_cmd(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap, uint32_t now_ms)
{
	(void)req; (void)len; (void)cap; (void)now_ms;
	reached++;
	out[0] = DL_ST_OK;
	return 3;
}
void hostlink_hotspot_exit(void) { reached++; }
// The radio operations of debuglink_view_radio.c: scan, tone burst, roaming, drive writes, key-ups, settings
uint8_t debuglink_radio_feature_op(uint8_t op, const uint8_t *a, uint16_t n)
{
	(void)op; (void)a; (void)n;
	reached++;
	return DL_ST_OK;
}
long input_inject_ptt(void);
long input_inject_ptt(void) { reached++; return 0; }
long input_inject_keys(void);
long input_inject_keys(void) { reached++; return 0; }

// The update loader's screen and image check, which none of these reach
long gfx_flush(void);
long gfx_flush(void) { return 0; }
long gfx_held(void);
long gfx_held(void) { return 0; }
long storage_crc32(void);
long storage_crc32(void) { return 0; }
long ui_draw_splash(void);
long ui_draw_splash(void) { return 0; }
long tr(void);
long tr(void) { return 0; }

static uint8_t wrote[DL_HDR + DL_REPLY_MAX + 2];
static size_t wrote_len;
size_t hostlink_write(const uint8_t *buf, size_t len)
{
	if (wrote_len + len > sizeof wrote)
		return 0;
	memcpy(wrote + wrote_len, buf, len);
	wrote_len += len;
	return len;
}

// One frame in on the cable; the reply's status
static uint8_t ask(uint8_t cmd, const uint8_t *req, uint16_t len)
{
	uint8_t frame[DL_HDR + 16 + 2];

	memcpy(frame + DL_HDR, req, len);
	size_t n = dl_frame(frame, cmd, 7, len);
	wrote_len = 0;
	now += 1000;	// past the radio operations' rate limit
	CHECK(side->feed(frame, n, hal_millis()) == n && wrote_len > DL_HDR + 2u);
	return wrote[DL_HDR];
}

static const uint8_t hold_on[] = { 1 }, hold_off[] = { 0 };
static const uint8_t usb_on[] = { DL_OP_USB_NETWORK, 1 }, usb_off[] = { DL_OP_USB_NETWORK, 0 };
static const uint8_t ppp_on[] = { DL_OP_PPP, 1 }, ppp_off[] = { DL_OP_PPP, 0 };
static const uint8_t stub_info[] = { 0 };

typedef struct {
	uint8_t cmd, op;
} op_t;

// One row a source of the audit: a session, a transmission, a write, or a test that resets the radio
static const op_t waits[] = {
	{ DL_CMD_SATELLITE, DL_SAT_OP_BEGIN }, { DL_CMD_SATELLITE, DL_SAT_OP_REPLACE_BEGIN },
	{ DL_CMD_SATELLITE, DL_SAT_OP_DATA }, { DL_CMD_SATELLITE, DL_SAT_OP_COMMIT },
	{ DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_STAGE }, { DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_STAGE_CHUNK },
	{ DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_SET }, { DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_SET_CHUNK },
	{ DL_CMD_SATELLITE, DL_SAT_OP_SYNC_CHANNELS }, { DL_CMD_SATELLITE, DL_SAT_OP_CLOCK_SET },
	{ DL_CMD_PATUNE, DL_PATUNE_OP_ROW }, { DL_CMD_PATUNE, DL_PATUNE_OP_CLEAR }, { DL_CMD_PATUNE, DL_PATUNE_OP_COMMIT },
	{ DL_CMD_HWOPT, DL_HWOPT_OP_SET }, { DL_CMD_AUDIO_PROBE, DL_PROBE_OP_REG_WRITE },
	{ DL_CMD_DMR_DATA, DL_DATA_OP_SMS }, { DL_CMD_DMR_DATA, DL_DATA_OP_CALL_ALERT },
	{ DL_CMD_DMR_DATA, DL_DATA_OP_RADIO_CHECK }, { DL_CMD_DMR_DATA, DL_DATA_OP_SETTINGS },
	{ DL_CMD_DMR_DATA, DL_DATA_OP_EMERGENCY }, { DL_CMD_DMR_DATA, DL_DATA_OP_IP_SEND },
	{ DL_CMD_APRS, DL_APRS_OP_SEND_NOW }, { DL_CMD_APRS, DL_APRS_OP_STATUS }, { DL_CMD_APRS, DL_APRS_OP_MESSAGE },
	{ DL_CMD_APRS, DL_APRS_OP_SET }, { DL_CMD_SNMP, DL_SNMP_OP_SET }, { DL_CMD_T3, DL_T3_START },
	{ DL_CMD_T3, DL_T3_STATUS }, { DL_CMD_CHIP_REG, 0 }, { DL_CMD_CRASH, DL_CRASH_OP_TEST },
	{ DL_CMD_WATCHDOG, DL_WDT_OP_TEST }, { DL_CMD_RX2, DL_RX2_OP_BRIDGE }, { DL_CMD_RX2, DL_RX2_OP_RESTART },
	{ DL_CMD_RX2, DL_RX2_OP_FORWARD }, { DL_CMD_RADIO, DL_OP_SCAN }, { DL_CMD_RADIO, DL_OP_SCAN_VFO },
	{ DL_CMD_RADIO, DL_OP_TONE_BURST }, { DL_CMD_RADIO, DL_OP_ROAM }, { DL_CMD_RADIO, DL_OP_DTMF },
	{ DL_CMD_RADIO, DL_OP_VOICE_TEST }, { DL_CMD_RADIO, DL_OP_TX_DRIVE }, { DL_CMD_RADIO, DL_OP_PA_KEYUP },
	{ DL_CMD_RADIO, DL_OP_PA_SWEEP }, { DL_CMD_RADIO, DL_OP_PA_KEYRUN }, { DL_CMD_RADIO, DL_OP_SETTING },
};
static const op_t goes[] = {
	{ DL_CMD_SATELLITE, DL_SAT_OP_INFO }, { DL_CMD_SATELLITE, DL_SAT_OP_LIST }, { DL_CMD_SATELLITE, DL_SAT_OP_ABORT },
	{ DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_GET }, { DL_CMD_SATELLITE, DL_SAT_OP_PROFILE_VALUES_GET },
	{ DL_CMD_SATELLITE, DL_SAT_OP_SYNC_CHANNELS_STATUS }, { DL_CMD_PATUNE, DL_PATUNE_OP_INFO },
	{ DL_CMD_PATUNE, DL_PATUNE_OP_GET }, { DL_CMD_PATUNE, DL_PATUNE_OP_GUIDED_GET },
	{ DL_CMD_PATUNE, DL_PATUNE_OP_LEVEL_INFO }, { DL_CMD_PATUNE, DL_PATUNE_OP_SLOT_LIST },
	{ DL_CMD_PATUNE, 6 }, { DL_CMD_PATUNE, 7 }, { DL_CMD_PATUNE, 9 }, { DL_CMD_PATUNE, 10 }, { DL_CMD_PATUNE, 12 },
	{ DL_CMD_HWOPT, DL_HWOPT_OP_LIST }, { DL_CMD_AUDIO_PROBE, DL_PROBE_OP_STATUS },
	{ DL_CMD_AUDIO_PROBE, DL_PROBE_OP_REG_READ }, { DL_CMD_DMR_DATA, DL_DATA_OP_INBOX }, { DL_CMD_RX2, DL_RX2_OP_INFO },
	{ DL_CMD_SUPPORT, DL_SUPPORT_OP_INFO }, { DL_CMD_PTT, 1 }, { DL_CMD_RADIO, DL_OP_HOTSPOT_EXIT },
	{ DL_CMD_CODEPLUG, 0 },	// CPS Fast asks for itself (hostlinkSessionTest)
};

// busy: refused, and the command itself never reached
static void check_op(op_t o, bool busy)
{
	const uint8_t req[5] = { o.op };

	reached = 0;
	checks++;
	uint8_t st = ask(o.cmd, req, o.cmd == DL_CMD_PTT ? 1u : sizeof req);
	if ((st == DL_ST_BUSY) != busy || reached != (busy ? 0u : 1u)) {
		printf("FAIL command 0x%02x op %u %s: status %u\n", o.cmd, o.op, menu ? "while calibrating" : "without it", st);
		failures++;
	}
}

int main(void)
{
	const uint16_t key = CODEPLUG_KEY_CH_TAG;	// any the command takes
	const uint8_t kv_set[] = { DL_CPKV_SET, (uint8_t)key, (uint8_t)(key >> 8), 0, 0, 1 };
	const uint8_t kv_del[] = { DL_CPKV_REMOVE, (uint8_t)key, (uint8_t)(key >> 8) };
	const uint8_t kv_get[] = { DL_CPKV_GET, (uint8_t)key, (uint8_t)(key >> 8), 0, 0 };

	debuglink_start();
	menu = true;
	CHECK(ask(DL_CMD_LINK_HOLD, hold_on, 1) == DL_ST_BUSY && hold == -1);
	CHECK(ask(DL_CMD_RADIO, usb_on, 2) == DL_ST_BUSY && usb == -1);
	CHECK(ask(DL_CMD_RADIO, ppp_on, 2) == DL_ST_BUSY && ppp == -1);
	CHECK(ask(DL_CMD_CPKV, kv_set, sizeof kv_set) == DL_ST_BUSY && ask(DL_CMD_CPKV, kv_del, sizeof kv_del) == DL_ST_BUSY);
	CHECK(kv_writes == 0 && ask(DL_CMD_CPKV, kv_get, sizeof kv_get) != DL_ST_BUSY);
	CHECK(ask(DL_CMD_STUB, stub_info, 1) == DL_ST_BUSY);
	CHECK(ask(DL_CMD_LINK_HOLD, hold_off, 1) == DL_ST_OK && hold == 0);
	CHECK(ask(DL_CMD_RADIO, usb_off, 2) == DL_ST_OK && usb == 0);
	CHECK(ask(DL_CMD_RADIO, ppp_off, 2) == DL_ST_OK && ppp == 0);
	CHECK(ask(DL_CMD_PING, NULL, 0) == DL_ST_OK);
	for (unsigned i = 0; i < sizeof waits / sizeof waits[0]; i++)
		check_op(waits[i], true);
	for (unsigned i = 0; i < sizeof goes / sizeof goes[0]; i++)
		check_op(goes[i], false);
	// A command number of a later firmware waits as well, until someone decides
	CHECK(ask(0x7E, hold_on, 1) == DL_ST_BUSY);
	menu = false;
	for (unsigned i = 0; i < sizeof waits / sizeof waits[0]; i++)
		check_op(waits[i], false);
	CHECK(ask(DL_CMD_LINK_HOLD, hold_on, 1) == DL_ST_OK && hold == 1);
	CHECK(ask(DL_CMD_RADIO, usb_on, 2) == DL_ST_OK && usb == 1);
	CHECK(ask(DL_CMD_RADIO, ppp_on, 2) == DL_ST_OK && ppp == 1);
	CHECK(ask(DL_CMD_CPKV, kv_set, sizeof kv_set) == DL_ST_OK && ask(DL_CMD_CPKV, kv_del, sizeof kv_del) == DL_ST_OK);
	CHECK(kv_writes == 2);
	CHECK(ask(DL_CMD_STUB, stub_info, 1) == DL_ST_UNAVAILABLE);	// this board has no room for a loader
	printf("debuglinkMenuTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
