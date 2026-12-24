// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Which copy of the codeplug the radio uses (design 195, sections 3 to 5): the old one at the open-firmware addresses,
// or one of two private banks that only a sync fills. Everything that reads the codeplug asks here for the address.
// Without CONFIG_CODEPLUG_SYNC every address is itself.
#ifndef RFOUNDRY_CP_BANK_H
#define RFOUNDRY_CP_BANK_H

#include "config.h"
#include "storage/decision_record.h"
#include "board.h"
#include "storage/storage.h"

#define CP_BANK_SECTORS		34u

#if CONFIG_CODEPLUG_SYNC

typedef enum {
	CP_BANK_OLD,
	CP_BANK_P,
	CP_BANK_Q,
	CP_BANK_UNKNOWN,	// cannot tell, or a newer format: no codeplug is read, edits are off
} cp_bank_t;

// The caller ID list's answers
#define CP_LIST_NOT_VALID	0u
#define CP_LIST_VALID		1u

// The two records: the codeplug's and the caller ID list's. Written by the start and by a sync only
extern decision_t cp_bank_record, cp_list_record;

// Mount, settle and read both records, choose the bank, finish its journal; with the old codeplug also what an older
// firmware's write left. In place of storage_init and the resumes
// in place of storage_init and the resumes. true: that work wrote the old codeplug
bool cp_bank_start(void);
cp_bank_t cp_bank(void);
// Use another bank from now on: the check of a new one before the decision
void cp_bank_use(cp_bank_t b);
uint32_t cp_bank_addr(cp_bank_t b);
// Flash address of sector i (0 to 33) of the old codeplug
uint32_t cp_bank_sector(unsigned i);
// The flash address behind a codeplug address; *run (may be NULL) = the bytes from there that stay together
uint32_t cp_phys(uint32_t addr, uint32_t *run);
bool cp_read(uint32_t addr, void *buf, uint32_t len);
bool cp_write(uint32_t addr, const void *buf, uint32_t len);
// Whether the caller ID list may be shown: never marked, or valid
bool cp_list_ok(void);

#else

static inline uint32_t cp_phys(uint32_t addr, uint32_t *run)
{
	(void)run;
	return addr;
}
static inline bool cp_list_ok(void) { return true; }
static inline bool cp_read(uint32_t addr, void *buf, uint32_t len) { return board.flash->read(addr, buf, len); }
static inline bool cp_write(uint32_t addr, const void *buf, uint32_t len) { return storage_write(addr, buf, len); }

#endif
#endif
