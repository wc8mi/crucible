// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// One build of drivers/flash/nand_sectors behind a table, so nandPowerTest can hold two of them: the tree's own and the
// released one (nandLayer.c)
#ifndef NAND_LAYER_H
#define NAND_LAYER_H

#include <stdint.h>
#include <stdbool.h>
#include "flash/nand_sectors/nand_sectors.h"

#define LAYER_BLOCKS	40u
#define LAYER_SECTORS	640u

typedef struct {
	const char *name;
	bool (*mount)(const nand_dev_t *dev, uint16_t sectors);
	bool (*read)(uint32_t addr, void *buf, uint32_t len);
	bool (*write)(uint32_t addr, const void *buf, uint32_t len);
	bool (*replace)(uint32_t addr, const void *buf);
	bool (*erase)(uint32_t addr);
	bool (*settled)(void);		// the released layer has no such answer: true
	void (*stats)(nand_sectors_stats_t *out);
	void (*save)(void);		// keep the layer's RAM, and put it back: a test repeats one operation many times
	void (*restore)(void);
} nand_layer_t;

extern const nand_layer_t layer_tree, layer_released;

#endif
