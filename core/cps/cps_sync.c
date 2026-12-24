// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
//
// The codeplug sync's session (cps_sync.h). The codeplug: the bank not in use is filled with what the program sends,
// what it leaves out is copied from the bank in use, the whole bank is compared, then one decision is written
// (storage/decision_record.h). The caller ID list stays in its place: "not valid" is decided before its first erase and
// "valid" after its last compare
#include <string.h>
#include "board.h"
#include "hal_crash.h"
#include "app/sync_mode.h"
#include "codeplug/codeplug.h"
#include "codeplug/codeplug_kv.h"
#include "codeplug/cp_bank.h"
#include "cps/cps_fast.h"
#include "cps/cps_sync.h"
#include "crash/crash.h"
#include "debuglink/debuglink.h"
#include "debuglink/dl_frame.h"
#include "dmr/dmr_emergency.h"
#include "settings/settings.h"

#if CONFIG_CODEPLUG_SYNC

#define CHUNK		64u
#define RESTART_MS	100u		// the reply goes out first
#define NO_PROGRAM_MS	60000u
#define SILENT_MS	30000u
#define NO_DATA_MS	300000u
#define DONE_MS		30000u
#define LISTS		2u

static struct {
	uint8_t step, error, part, target;
	uint8_t next;			// CHECK: the next sector
	uint8_t lists, list;		// CHECK: ranges, and the one being read
	bool fresh;			// nothing to copy from: every sector must come
	bool restart, enter;
	uint32_t sent[2];		// a bit per codeplug sector
	uint32_t crc, want;
	uint32_t at;
	uint32_t blocks;
	uint32_t heard_ms, data_ms, restart_ms;
	struct { uint32_t addr, len, crc; } range[LISTS];
	uint8_t id[DECISION_ID_LEN];
} s;

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static void put32(uint8_t *p, uint32_t v)
{
	for (unsigned i = 0; i < 4; i++) {
		p[i] = (uint8_t)(v >> (8u * i));
	}
}

static void fail(uint8_t error)
{
	s.step = CPS_SYNC_FAILED;
	s.error = error;
}

static void restart_in(uint32_t ms, bool enter, uint32_t now_ms)
{
	s.restart = true;
	s.enter = enter;
	s.restart_ms = now_ms + ms;
}

// What keeps the radio from a restart now
static uint8_t blocked(void)
{
	const hal_flash_map_t *m = storage_map();
	if (!storage_ready() || m->native_size < STORAGE_NATIVE_PLAN) {
		return CPS_SYNC_WAIT_AREA;	// this radio keeps the older way
	}
	if (debuglink_transmitting()) {
		return CPS_SYNC_WAIT_TX;
	}
	return dmr_emergency_pending() ? CPS_SYNC_WAIT_EMERGENCY : CPS_SYNC_WAIT_NONE;
}

static bool crc_flash(uint32_t addr, uint32_t len, uint32_t *crc)
{
	uint8_t c[CHUNK];
	for (uint32_t off = 0; off < len; off += CHUNK) {
		uint32_t n = len - off < CHUNK ? len - off : CHUNK;
		if (!board.flash->read(addr + off, c, n)) {
			return false;
		}
		*crc = storage_crc32(*crc, c, n);
	}
	return true;
}

static bool blank(const uint8_t *p)
{
	for (unsigned i = 0; i < STORAGE_SECTOR; i++) {
		if (p[i] != 0xFFu) {
			return false;
		}
	}
	return true;
}

// One sector erased, written and compared
static bool put_sector(uint32_t addr, const uint8_t *data)
{
	uint32_t crc = 0;
	return board.flash->erase(addr) && (blank(data) || board.flash->write(addr, data, STORAGE_SECTOR)) &&
	       crc_flash(addr, STORAGE_SECTOR, &crc) && crc == storage_crc32(0, data, STORAGE_SECTOR);
}

static int sector_of(uint32_t addr)
{
	for (unsigned i = 0; i < CP_BANK_SECTORS; i++) {
		if (cp_bank_sector(i) == addr) {
			return (int)i;
		}
	}
	return -1;
}

bool cps_sync_open(void)
{
	return s.step == CPS_SYNC_FILL;
}

bool cps_sync_takes(uint32_t addr)
{
	return s.step == CPS_SYNC_FILL && (s.part == CPS_SYNC_CODEPLUG) == (sector_of(addr) >= 0);
}

bool cps_sync_block(uint32_t addr, const uint8_t *data, uint32_t now_ms)
{
	// A settings area that would wipe the radio's keys (codeplug-settings.md 6): the program leaves the block out, and
	// the one in use is copied
	if (!cps_sync_takes(addr) || (s.part == CPS_SYNC_CODEPLUG && codeplug_kv_keep(cp_phys(addr, NULL), data))) {
		return false;
	}
	if (s.part == CPS_SYNC_CODEPLUG) {
		unsigned i = (unsigned)sector_of(addr);
		uint32_t bit = 1uL << (i % 32u);
		s.sent[i / 32u] &= ~bit;
		if (!put_sector(cp_bank_addr((cp_bank_t)s.target) + i * STORAGE_SECTOR, data)) {
			return false;
		}
		s.sent[i / 32u] |= bit;
	} else {
		if (!put_sector(addr, data)) {
			return false;
		}
		s.blocks++;
	}
	s.data_ms = now_ms;
	return true;
}

// An older firmware's staged write that never finished may have touched the list
static bool old_work(void)
{
	uint8_t b[CHUNK];
	if (storage_staging_size() == 0) {
		return false;
	}
	storage_lock();
	bool ok = board.flash->read(storage_map()->staging_addr, b, sizeof(b));
	storage_unlock();
	if (!ok) {
		return true;
	}
	for (unsigned i = 0; i < sizeof(b); i++) {
		if (b[i] != 0xFFu) {
			return true;
		}
	}
	return false;
}

static bool list_not_valid(const uint8_t *id)
{
	if (cp_list_record.state == DECISION_MADE && cp_list_record.answer == CP_LIST_NOT_VALID) {
		return true;
	}
	return decision_prepare(&cp_list_record) && decision_write(&cp_list_record, CP_LIST_NOT_VALID, id);
}

static bool finished(const decision_t *d, uint8_t answer, const uint8_t *id)
{
	return d->state == DECISION_MADE && d->answer == answer && memcmp(d->id, id, DECISION_ID_LEN) == 0;
}

static uint8_t begin(const uint8_t *a, uint32_t now_ms)
{
	uint8_t part = a[0];
	const uint8_t *id = &a[2];
	cp_bank_t used = cp_bank();
	bool list = part == CPS_SYNC_LIST;
	const decision_t *d = list ? &cp_list_record : &cp_bank_record;

	if (finished(d, list ? CP_LIST_VALID : cp_bank_record.answer, id)) {
		return 1;
	}
	memset(s.sent, 0, sizeof(s.sent));
	s.part = part;
	s.error = CPS_SYNC_E_NONE;
	s.blocks = 0;
	s.next = 0;
	s.crc = 0;
	s.data_ms = now_ms;
	memcpy(s.id, id, sizeof(s.id));
	s.step = CPS_SYNC_FILL;
	if (d->state == DECISION_NEWER) {
		fail(CPS_SYNC_E_NEWER);
		return 0;
	}
	if (list) {
		if (!list_not_valid(id)) {
			fail(CPS_SYNC_E_FLASH);
		}
		return 0;
	}
	s.fresh = used != CP_BANK_P && used != CP_BANK_Q;
	if (s.fresh && a[1] == 0) {
		fail(CPS_SYNC_E_INCOMPLETE);
		return 0;
	}
	s.target = used == CP_BANK_P ? CP_BANK_Q : CP_BANK_P;
	// The list first: its record must say so before the trace of the old work can go
	if ((used == CP_BANK_OLD && old_work() && (cp_list_record.state == DECISION_NEWER || !list_not_valid(id))) ||
	    !decision_prepare(&cp_bank_record) || !storage_bank_journal_erase()) {
		fail(CPS_SYNC_E_FLASH);
	}
	return 0;
}

static bool commit(const uint8_t *a, uint16_t n)
{
	if (s.step != CPS_SYNC_FILL) {
		return false;
	}
	if (s.part == CPS_SYNC_CODEPLUG) {
		if (n != 4u) {
			return false;
		}
		s.want = get32(a);
		for (unsigned i = 0; s.fresh && i < CP_BANK_SECTORS; i++) {
			if ((s.sent[i / 32u] & (1uL << (i % 32u))) == 0) {
				fail(CPS_SYNC_E_INCOMPLETE);
				return true;
			}
		}
	} else {
		if (n == 0 || n % 12u != 0 || n > LISTS * 12u) {
			return false;
		}
		s.lists = (uint8_t)(n / 12u);
		s.list = 0;
		s.at = 0;
		for (unsigned i = 0; i < s.lists; i++, a += 12) {
			uint32_t off = get32(a), len = get32(a + 4), size = board.flash->size;
			uint32_t addr = storage_map()->openfw_eeprom + off;
			if (off > size || len > size || addr > size || len > size - addr) {
				return false;
			}
			s.range[i].addr = addr;
			s.range[i].len = len;
			s.range[i].crc = get32(a + 8);
		}
	}
	s.crc = 0;
	s.next = 0;
	s.step = CPS_SYNC_CHECK;
	return true;
}

static void decide(decision_t *d, uint8_t answer)
{
	s.step = CPS_SYNC_DECIDE;
	bool ok = decision_write(d, answer, s.id);
	if (ok && d == &cp_bank_record) {
		cp_bank_use((cp_bank_t)answer);		// another sync in this session fills the other one
	}
	s.step = ok ? CPS_SYNC_DONE : CPS_SYNC_NOT_KNOWN;
}

// The new bank as the radio will read it
static bool bank_good(void)
{
	cp_bank_t used = cp_bank();
	cp_bank_use((cp_bank_t)s.target);
	bool ok = codeplug_init() == CODEPLUG_OPENFW && !codeplug_foreign();
	cp_bank_use(used);
	return ok;
}

// One sector a pass, so the program's STATUS is answered between them
static void check_codeplug(void)
{
	unsigned i = s.next;
	uint32_t to = cp_bank_addr((cp_bank_t)s.target) + i * STORAGE_SECTOR;

	if (i == CP_BANK_SECTORS) {
		if (s.crc != s.want || !bank_good()) {
			fail(CPS_SYNC_E_CHECK);
		} else {
			decide(&cp_bank_record, s.target);
		}
		return;
	}
	if ((s.sent[i / 32u] & (1uL << (i % 32u))) != 0) {
		if (!crc_flash(to, STORAGE_SECTOR, &s.crc)) {
			fail(CPS_SYNC_E_FLASH);
			return;
		}
	} else {
		uint8_t *buf = storage_buffer_acquire();
		if (buf == NULL) {
			return;			// the next pass
		}
		bool ok = board.flash->read(cp_bank_addr(cp_bank()) + i * STORAGE_SECTOR, buf, STORAGE_SECTOR) &&
			  put_sector(to, buf);
		storage_buffer_release();
		if (!ok) {
			fail(CPS_SYNC_E_FLASH);
			return;
		}
	}
	s.next++;
}

static void check_list(void)
{
	if (s.list == s.lists) {
		// A new sector for "valid"
		if (!decision_prepare(&cp_list_record)) {
			fail(CPS_SYNC_E_FLASH);
		} else {
			decide(&cp_list_record, CP_LIST_VALID);
		}
		return;
	}
	uint32_t left = s.range[s.list].len - s.at;
	uint32_t n = left < STORAGE_SECTOR ? left : STORAGE_SECTOR;
	if (!crc_flash(s.range[s.list].addr + s.at, n, &s.crc)) {
		fail(CPS_SYNC_E_FLASH);
		return;
	}
	s.at += n;
	if (n == left) {
		if (s.crc != s.range[s.list].crc) {
			fail(CPS_SYNC_E_CHECK);
		}
		s.list++;
		s.at = 0;
		s.crc = 0;
	}
}

static uint8_t *put_record(uint8_t *p, const decision_t *d)
{
	p[0] = (uint8_t)d->state;
	p[1] = d->answer;
	put32(p + 2, d->number);
	memcpy(p + 6, d->id, DECISION_ID_LEN);
	return p + 6 + DECISION_ID_LEN;
}

size_t cps_sync_cmd(const uint8_t *a, uint16_t n, uint8_t *out, size_t cap, uint32_t now_ms)
{
	uint8_t op = n > 0 ? a[0] : 0xFFu;

	if (cap < 5u + 2u * (6u + DECISION_ID_LEN)) {
		out[0] = DL_ST_BAD_ARG;
		return 1;
	}
	out[0] = DL_ST_OK;
	if (op == CPS_SYNC_STATUS) {
		s.heard_ms = now_ms;
		out[1] = sync_mode();
		out[2] = s.step;
		out[3] = s.error;
		out[4] = old_work();
		return (size_t)(put_record(put_record(out + 5, &cp_bank_record), &cp_list_record) - out);
	}
	if (op == CPS_SYNC_REQUEST && !sync_mode()) {
		out[1] = blocked();
		if (out[1] == CPS_SYNC_WAIT_NONE) {
			restart_in(RESTART_MS, true, now_ms);
		}
		return 2;
	}
	if (!sync_mode() || s.restart) {
		out[0] = DL_ST_REFUSED;
		return 1;
	}
	s.heard_ms = now_ms;
	switch (op) {
	case CPS_SYNC_BEGIN:
		if (n != 3u + DECISION_ID_LEN || a[1] > CPS_SYNC_LIST || s.step == CPS_SYNC_CHECK ||
		    s.step == CPS_SYNC_NOT_KNOWN) {
			break;
		}
		out[1] = begin(a + 1, now_ms);
		out[2] = s.error;
		return 3;
	case CPS_SYNC_COMMIT:
		if (!commit(a + 1, (uint16_t)(n - 1u))) {
			break;
		}
		return 1;
	case CPS_SYNC_LEAVE:
		restart_in(RESTART_MS, false, now_ms);
		return 1;
	default:
		break;
	}
	out[0] = DL_ST_BAD_ARG;
	return 1;
}

static void limits(uint32_t now_ms)
{
	bool quiet = now_ms - s.heard_ms > (s.heard_ms == 0 ? NO_PROGRAM_MS : SILENT_MS);

	if (s.step == CPS_SYNC_FILL && (quiet || now_ms - s.data_ms > NO_DATA_MS)) {
		fail(CPS_SYNC_E_LINK);
	}
	if (s.step == CPS_SYNC_NOT_KNOWN || (quiet && s.step == CPS_SYNC_IDLE && !sync_mode_asks()) ||
	    ((s.step == CPS_SYNC_DONE || s.step == CPS_SYNC_FAILED) && now_ms - s.heard_ms > DONE_MS)) {
		restart_in(RESTART_MS, false, now_ms);
	}
}

void cps_sync_tick(uint32_t now_ms)
{
	if (s.restart) {
		if ((int32_t)(now_ms - s.restart_ms) < 0) {
			return;
		}
		s.restart = false;
		if (!sync_mode()) {
			if (blocked() != CPS_SYNC_WAIT_NONE) {
				return;		// a transmission began since the reply
			}
			settings_flush();
		}
		(void)crash_reboot(board.system, HAL_REBOOT_NORMAL, s.enter ? CRASH_WHY_SYNC : CRASH_WHY_CPS);
		return;
	}
	if (!sync_mode()) {
		return;
	}
	if (s.step == CPS_SYNC_CHECK) {
		if (s.part == CPS_SYNC_CODEPLUG) {
			check_codeplug();
		} else {
			check_list();
		}
		return;
	}
	limits(now_ms);
}

void cps_sync_leave(void)
{
	s.restart_ms = 0;
	s.enter = false;
	s.restart = true;
}

void cps_sync_get(cps_sync_view_t *out)
{
	uint32_t a = s.sent[0], b = s.sent[1];
	out->step = s.step;
	out->error = s.error;
	out->part = s.part;
	out->sectors = (uint8_t)(__builtin_popcount(a) + __builtin_popcount(b));
	out->blocks = s.blocks;
}

#endif
