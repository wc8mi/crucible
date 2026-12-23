// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// DM-32UV transmit power tuning (pa_tune_dm32.c, hal/hal_pa_tune.h, hardware-dm32.md 11.5). Apart from dm32.h, so the
// host test builds it without the platform
#ifndef DM32_PA_TUNE_H
#define DM32_PA_TUNE_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_flash.h"
#include "hal_pa_tune.h"
#include "cal/baofeng/baofeng_cal.h"

// The power tuning sector in the data flash (hardware-dm32.md 10.1): after the stub's write test sector 0x71E000,
// before the open-firmware flash image
#define DM32_PA_SECTOR		0x71F000u
#define DM32_PA_SECTOR_SIZE	0x1000u
// The record's payload: own row bytes, VHF low, mid, high x 5 points, then UHF the same; 0 = the factory's
#define DM32_PA_TUNE_BYTES	(2u * BF_CAL_PA_ROWS * BF_CAL_PA_POINTS)	// legacy payload, factory rows only

// At start-up, after the factory calibration (bf_cal_load) and the flash's init: reads the stored tuning from flash
// and lays the bands that pass over the factory rows. NULL or a flash without 4 KB sectors: the factory rows, and set
// can't store
void dm32_pa_tune_load(const hal_flash_t *flash);
uint16_t dm32_pa_tune_drive(uint32_t hz, uint8_t level);
// The PTT key-up's calibration trial, 0 if it does not apply to this transmission. Every PTT key-up (ptt) uses the
// armed trial up, as a refused press does; only a simplex one (false too where the board refuses the key-up) at its
// frequency and mode keys it. Any other key-up (a beacon, a tone burst) leaves the trial for the user's press
uint16_t dm32_pa_tune_trial(uint32_t hz, bool ptt, bool simplex, bool fm, bool dmr, uint32_t now_ms);
// The factory calibration's High row at hz, without the tuning table
uint16_t dm32_pa_factory_high(uint32_t hz);
extern const hal_pa_tune_t dm32_pa_tune;

#endif
