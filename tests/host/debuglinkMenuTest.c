// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// While the calibration menu is open (radio_pa_menu_wanted) the debug link starts nothing the menu's restart would
// interrupt: a client's hold, the network personality, PPP, a codeplug settings write and the update loader answer
// "busy", through the real command switch. Letting go, switching back and reading still work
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

// The update loader's screen and image check, which none of these reach
size_t debuglink_cmd_patune(const uint8_t *req, uint16_t len, uint8_t *out, size_t cap)
{
	(void)req; (void)len; (void)out; (void)cap;
	return 0;
}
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
	menu = false;
	CHECK(ask(DL_CMD_LINK_HOLD, hold_on, 1) == DL_ST_OK && hold == 1);
	CHECK(ask(DL_CMD_RADIO, usb_on, 2) == DL_ST_OK && usb == 1);
	CHECK(ask(DL_CMD_RADIO, ppp_on, 2) == DL_ST_OK && ppp == 1);
	CHECK(ask(DL_CMD_CPKV, kv_set, sizeof kv_set) == DL_ST_OK && ask(DL_CMD_CPKV, kv_del, sizeof kv_del) == DL_ST_OK);
	CHECK(kv_writes == 2);
	CHECK(ask(DL_CMD_STUB, stub_info, 1) == DL_ST_UNAVAILABLE);	// this board has no room for a loader
	printf("debuglinkMenuTest: %d checks, %d failed\n", checks, failures);
	return failures != 0;
}
