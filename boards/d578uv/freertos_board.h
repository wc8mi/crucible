// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// FreeRTOS settings this radio changes from platform/gd32f30x/FreeRTOSConfig.h (read before its defaults)
#ifndef FREERTOS_BOARD_H
#define FREERTOS_BOARD_H

#include "config.h"

// board.mk passes -DRADIO_TASK_STACK; keep a default so this header alone still sizes the heap
#ifndef RADIO_TASK_STACK
#define RADIO_TASK_STACK	708
#endif

#if CONFIG_DMR
// The RTOS heap holds every task stack and queue, and main RAM (96 KB, no CCM) is this radio's limit with DMR on. The
// task stacks are sized to their deepest chains (board.mk) and there is no timer task (FreeRTOSConfig.h): at 22 KB
// with P25's vocoder task and larger stacks the heap's least free since start was 1216 bytes on the radio after P25
// calls (the debug link's tasks view, tasks.heap_min_free). With the sizing, 20.5 KB + 64 bytes keeps 2.1 KB after P25
// calls, above the 2 KB tests/hil/test_task_stacks.py asks for
// Crucible: 304 bytes more than RadioFoundry's 20.5 KB + 64, for the larger radio, modem and vocoder task stacks its
// deeper chains need (board.mk RADIO_TASK_STACK baseline 704; modem_d578uv.c MODEM_TASK_STACK 496 -> 526 with YSF,
// +120 B of stack RAM, about 104 B less spare heap after P25 calls), so the spare stays where RadioFoundry measured
// it. Extra radio-task words beyond 704 (default 708, maximal 802 via MAXIMAL_VARS) grow this heap by the same bytes
#define configTOTAL_HEAP_SIZE	(20 * 1024 + 880 + (RADIO_TASK_STACK - 704) * 4)
#endif

#endif
