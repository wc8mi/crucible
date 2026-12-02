// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// MD-9600 data flash: the map the core gets and the board's own record sector (docs/spec/hardware-md9600.md 12.2).
//
// The factory calibration and the hardware options are in the flash's security registers 1-3, outside the main
// array. Nothing in this firmware can write them: the SPI NOR driver has no security register erase or program and
// never writes a status register (so the registers' one-time lock bits stay as they are). The host test checks that
// no such command ever reaches the chip.
#ifndef STORE_MD9600_H
#define STORE_MD9600_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_flash.h"
#include "rfplan_md9600.h"

#define MD9600_STORE_FULL_SIZE		0x1000000u	// the map needs the 16 MB part
#define MD9600_STORE_SECTOR_SIZE	0x1000u
// The board record sector: in the hole between the core's journal (0x019000-0x01AFFF) and the open-firmware flash
// image (0x020000), which no CPS address maps to
#define MD9600_STORE_REV_SECTOR		0x01F000u
// The power tuning sector, in the same hole: a person's own PA rows (pa_tune_md9600.c), never the factory ones
#define MD9600_STORE_PA_SECTOR		0x01E000u
// A power tuning record: "M9P1", the own values (MD9600_PA_TUNE_BYTES: UHF rows 0-3 x 9 points, then VHF rows 0-3 x
// 5 points, row by row; 0 = the factory value applies), then the CRC-32 of the 60 bytes before it, little endian
#define MD9600_PA_TUNE_BYTES		56u
#define MD9600_PA_RECORD_SIZE		64u

extern const hal_flash_map_t md9600_flash_map;

// The stored board revision. Records (rfplan_md9600.h, 8 bytes) are appended to the sector and the newest valid one
// counts, so a power cut while one is written leaves the one before it; the sector is erased only when it is full.
// MD9600_REV_UNKNOWN when there is none, the flash isn't usable or its map isn't this one
md9600_rev_t md9600_store_rev_load(const hal_flash_t *f);
// Store rev (skipped when it is already the stored one); true once it reads back
bool md9600_store_rev_save(const hal_flash_t *f, md9600_rev_t rev);
// The stored power tuning, as the revision: appended, the newest valid record counts. False when there is none (all
// zero then), the flash isn't usable or its map isn't this one
bool md9600_store_pa_load(const hal_flash_t *f, uint8_t own[MD9600_PA_TUNE_BYTES]);
// Store own (all zero: back to factory); skipped when it is the stored one. True once it reads back. A cut while a
// full sector is erased loses the tuning, and the factory values apply: the safe side
bool md9600_store_pa_save(const hal_flash_t *f, const uint8_t own[MD9600_PA_TUNE_BYTES]);

#endif
