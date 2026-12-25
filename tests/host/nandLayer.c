// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Compiled once per build of the layer: LAYER_SOURCE is its .c file, LAYER_ID the name it gets. The layer's functions
// are renamed, so two builds link into one test
#define JOIN2(a, b)	a##_##b
#define JOIN(a, b)	JOIN2(a, b)
#define FN(name)	JOIN(LAYER_ID, name)
#define nand_sectors_mount	FN(mount_)
#define nand_sectors_crc	FN(crc_)
#define nand_sectors_crc_ff	FN(crc_ff_)
#define nand_sectors_size	FN(size_)
#define nand_sectors_read	FN(read_)
#define nand_sectors_write	FN(write_)
#define nand_sectors_replace	FN(replace_)
#define nand_sectors_erase	FN(erase_)
#define nand_sectors_get_stats	FN(get_stats_)
#define nand_sectors_settled	FN(settled_)
#include LAYER_SOURCE
#include "nandLayer.h"

typedef struct {
	nand_sectors_t ns;
	uint16_t map[LAYER_SECTORS];
	uint8_t live[LAYER_BLOCKS], flags[LAYER_BLOCKS];
	uint32_t order[LAYER_BLOCKS];
} ram_t;

static ram_t ram, kept;

static bool l_mount(const nand_dev_t *dev, uint16_t sectors)
{
	memset(&ram, 0xA5, sizeof(ram));	// whatever a start finds in RAM
	ram.ns.dev = dev;
	ram.ns.sectors = sectors;
	ram.ns.map = ram.map;
	ram.ns.live = ram.live;
	ram.ns.flags = ram.flags;
	ram.ns.order = ram.order;
	return nand_sectors_mount(&ram.ns);
}

static bool l_read(uint32_t addr, void *buf, uint32_t len) { return nand_sectors_read(&ram.ns, addr, buf, len); }
static bool l_write(uint32_t addr, const void *buf, uint32_t len) { return nand_sectors_write(&ram.ns, addr, buf, len); }
static bool l_replace(uint32_t addr, const void *buf) { return nand_sectors_replace(&ram.ns, addr, buf); }
static bool l_erase(uint32_t addr) { return nand_sectors_erase(&ram.ns, addr); }
#ifdef LAYER_RELEASED
static bool l_settled(void) { return true; }
#else
static bool l_settled(void) { return nand_sectors_settled(&ram.ns); }
#endif
static void l_stats(nand_sectors_stats_t *out) { nand_sectors_get_stats(&ram.ns, out); }
static void l_save(void) { kept = ram; }
static void l_restore(void) { ram = kept; }

#define STR2(x)	#x
#define STR(x)	STR2(x)
const nand_layer_t LAYER_ID = {
	STR(LAYER_ID), l_mount, l_read, l_write, l_replace, l_erase, l_settled, l_stats, l_save, l_restore,
};
