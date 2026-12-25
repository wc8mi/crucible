// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// A simulated SPI NOR flash for host tests, as a hal_flash_t: programming only clears bits (old & new), erase sets a
// 4 KB sector to 0xFF, and a power cut can be armed after a number of "units" (one programmed byte or one erase):
// the operation in progress is torn (the bytes after the cut are not programmed; a torn erase leaves the sector
// half old, half erased), and every operation fails until sim_flash_power_on().
#ifndef SIM_FLASH_H
#define SIM_FLASH_H

#include <stdint.h>
#include <stdbool.h>
#include "hal_flash.h"

#define SIM_FLASH_SECTOR	4096u

extern hal_flash_t sim_flash;
extern uint8_t *sim_flash_data;

// A fresh flash of size bytes, all erased, with the given map (NULL: none)
void sim_flash_create(uint32_t size, const hal_flash_map_t *map);
void sim_flash_free(void);
// Arm a power cut after units more units; 0 disarms
void sim_flash_cut_after(uint32_t units);
// Arm a power cut in the very next unit
void sim_flash_cut_next(void);
bool sim_flash_is_cut(void);
// What a torn erase leaves, in place of the half erased sector above: fn gets the sector as it was and changes it. The
// cells of a real NOR sector are first programmed to 0 and then cross to 1 each at its own speed, so a cut can leave
// any bits in either state. NULL: the default again
void sim_flash_torn_erase(void (*fn)(uint8_t sector[SIM_FLASH_SECTOR]));
// One fault, n calls from now (0: the next). SIM_FAIL counts every call: a read fails, a write programs half its bytes
// (of a single byte, half its bits) and an erase does half the sector, and both report it. The others count writes and
// erases only. SIM_SILENT: the same halves, reported as done. SIM_CUT: the same halves, then the power is off.
// SIM_WEAK: the power goes and leaves the
// cells of the page or sector on their way: what they read as is drawn at each sim_flash_power_on (sim_flash_draw),
// until they are programmed or erased to the end. Any other fault is replaced
typedef enum { SIM_NO_FAULT, SIM_FAIL, SIM_SILENT, SIM_CUT, SIM_WEAK } sim_fault_t;
void sim_flash_fault(sim_fault_t kind, uint32_t n);
// What the weak cells read as from the next power on: as before the call, as after it, or each bit by chance. Before
// the first SIM_WEAK
typedef enum { SIM_READ_OLD, SIM_READ_NEW, SIM_READ_MIXED, SIM_DRAWS } sim_draw_t;
void sim_flash_draw(sim_draw_t draw, uint32_t seed);
// After n more reads, times of them fail (UINT32_MAX: all from there on); writes and erases work. times 0 clears it.
// sim_flash_unread() says how many have failed since
void sim_flash_fail_reads(uint32_t n, uint32_t times);
uint32_t sim_flash_unread(void);
// While held, reads neither fail nor count for it
void sim_flash_hold_reads(bool on);
// Forget the weak cells, for a test that restores the flash itself
void sim_flash_sure(void);
// Whether the armed fault has happened
bool sim_flash_faulted(void);
void sim_flash_power_on(void);
// Units used so far (programmed bytes + erases), and erases per sector so far
uint32_t sim_flash_units(void);
uint32_t sim_flash_erases(uint32_t addr);
// Read calls so far, for a test of how much a reader reads
uint32_t sim_flash_reads(void);
// A worn range: programs there fail (nothing programmed); erases still work. len 0 clears it
void sim_flash_bad_range(uint32_t addr, uint32_t len);
// An unreadable range: reads that touch it fail. len 0 clears it
void sim_flash_bad_read(uint32_t addr, uint32_t len);
// Count an operation that programs a 1 where the flash holds a 0 (a missing erase), as an error
uint32_t sim_flash_violations(void);

#endif
