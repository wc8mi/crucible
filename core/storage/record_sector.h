// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// A board's small record in a flash sector of its own, safe from power cuts: each save appends a record (4 magic
// bytes, the payload, the CRC-32 of the bytes before it, little endian) and the newest valid one counts, so a cut while
// one is written leaves the one before it. A torn record fails its CRC and is passed over. The sector is erased only
// when it is full. The payload that reads back when nothing is stored is all zero, so a board uses zero for "nothing
// set" and saving it to a blank sector writes nothing. Used by the boards' power tuning stores (hal_pa_tune.h).
#ifndef RFOUNDRY_RECORD_SECTOR_H
#define RFOUNDRY_RECORD_SECTOR_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_flash.h"

#define RECORD_SECTOR_RECORD_MAX	256u	// magic + payload + CRC

typedef struct {
	uint32_t addr;		// the sector, on an erase boundary; nothing else in it
	uint32_t size;		// the sector's size (the flash's erase size)
	char magic[4];		// the record's mark: a new layout of the payload takes a new mark
	uint16_t record_size;	// 4 + payload + 4, up to RECORD_SECTOR_RECORD_MAX; the sector holds size / record_size
} record_sector_t;

#define RECORD_SECTOR_PAYLOAD(s)	((uint32_t)(s)->record_size - 8u)

// The newest valid record's payload; false when there is none (the payload is all zero then) or the flash failed
bool record_sector_load(const hal_flash_t *f, const record_sector_t *s, uint8_t *payload);
// Append payload; true once it reads back. Skipped when it is the stored one, or all zero with nothing stored, and the
// flash can be relied on (hal_flash_dependable)
bool record_sector_save(const hal_flash_t *f, const record_sector_t *s, const uint8_t *payload);

#endif
