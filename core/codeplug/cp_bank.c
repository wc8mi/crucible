// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
#include "codeplug/cp_bank.h"
#include "cps/cps_fast.h"
#include "net/tftp_codeplug.h"

#if CONFIG_CODEPLUG_SYNC

// The codeplug's sectors: file offsets as TFTP and the CPS show them, in the order a bank holds them
static const struct {
	uint32_t off;		// below 0x10000 the EEPROM image, from 0x20000 the flash image
	uint8_t sectors;
} parts[] = {
	{ 0x00000u, 11 },	// 0x0000-0xAFFF
	{ 0x0E000u, 1 },	// the settings area (codeplug_kv.h)
	{ 0x20000u, 2 },
	{ 0x9B000u, 20 },
};
#define PARTS	(sizeof(parts) / sizeof(parts[0]))

decision_t cp_bank_record, cp_list_record;
static cp_bank_t bank;

static uint32_t part_addr(unsigned i)
{
	const hal_flash_map_t *m = storage_map();
	return parts[i].off < 0x10000u ? m->openfw_eeprom + parts[i].off : m->openfw_flash + (parts[i].off - 0x20000u);
}

cp_bank_t cp_bank(void)
{
	return bank;
}

void cp_bank_use(cp_bank_t b)
{
	bank = b;
}

uint32_t cp_bank_addr(cp_bank_t b)
{
	return b == CP_BANK_OLD || b == CP_BANK_UNKNOWN ? 0 :
	       storage_map()->native_addr + (b == CP_BANK_P ? STORAGE_BANK_P : STORAGE_BANK_Q);
}

uint32_t cp_bank_sector(unsigned i)
{
	unsigned k = 0;
	while (i >= parts[k].sectors) {
		i -= parts[k++].sectors;
	}
	return part_addr(k) + i * STORAGE_SECTOR;
}

uint32_t cp_phys(uint32_t addr, uint32_t *run)
{
	uint32_t at = cp_bank_addr(bank), left = UINT32_MAX;

	for (unsigned i = 0; bank != CP_BANK_OLD && i < PARTS; i++) {
		uint32_t a = part_addr(i), n = parts[i].sectors * STORAGE_SECTOR;
		if (addr - a < n) {
			if (run != NULL) {
				*run = n - (addr - a);
			}
			return at != 0 ? at + (addr - a) : UINT32_MAX;
		}
		if (a > addr && a - addr < left) {
			left = a - addr;
		}
		at += at != 0 ? n : 0;
	}
	if (run != NULL) {
		*run = left;
	}
	return addr;
}

bool cp_read(uint32_t addr, void *buf, uint32_t len)
{
	uint8_t *p = buf;

	while (len > 0) {
		uint32_t n, a = cp_phys(addr, &n);
		n = n < len ? n : len;
		if (a == UINT32_MAX || !board.flash->read(a, p, n)) {
			return false;
		}
		addr += n;
		p += n;
		len -= n;
	}
	return true;
}

// A record never crosses a part's end, so it stays one journal transaction
bool cp_write(uint32_t addr, const void *buf, uint32_t len)
{
	uint32_t n, a = cp_phys(addr, &n);
	return a != UINT32_MAX && n >= len && storage_write(a, buf, len);
}

bool cp_list_ok(void)
{
	return cp_list_record.state == DECISION_NONE ||
	       (cp_list_record.state == DECISION_MADE && cp_list_record.answer == CP_LIST_VALID);
}

bool cp_bank_start(void)
{
	bool written = false;
	const hal_flash_map_t *m;

	bank = CP_BANK_OLD;
	storage_init();
	m = storage_map();
	if (storage_ready() && m->native_size >= STORAGE_NATIVE_PLAN) {
		decision_start(&cp_bank_record, m->native_addr + STORAGE_BANK_RECORD);
		decision_start(&cp_list_record, m->native_addr + STORAGE_LIST_RECORD);
		switch (cp_bank_record.state) {
		case DECISION_NONE:
			break;
		case DECISION_MADE:
			bank = cp_bank_record.answer == CP_BANK_P || cp_bank_record.answer == CP_BANK_Q ?
			       (cp_bank_t)cp_bank_record.answer : CP_BANK_UNKNOWN;
			break;
		default:
			bank = CP_BANK_UNKNOWN;
			break;
		}
	}
	if (bank == CP_BANK_UNKNOWN) {
		return false;		// nothing pending is finished: which bank it is for isn't known
	}
	storage_start(cp_bank_addr(bank));
	if (bank == CP_BANK_OLD) {
		// What an older firmware's write left. With a private bank it can only reach the old codeplug
		written = cps_fast_resume();
#if CONFIG_TFTP
		written = tftp_codeplug_resume() || written;
#endif
	}
	return written;
}

#endif
