// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host stand-in for FreeRTOS.h, for inputTaskTest only: the types and macros core/input/input_task.c uses. The test
// runs the task alone, so a critical section has nothing to keep out
#ifndef INPUT_STUB_FREERTOS_H
#define INPUT_STUB_FREERTOS_H

#include <assert.h>
#include <stdint.h>

typedef uint32_t TickType_t;
typedef long BaseType_t;
typedef unsigned long UBaseType_t;

#define pdTRUE			1
#define portMAX_DELAY		UINT32_MAX
#define pdMS_TO_TICKS(ms)	((TickType_t)(ms))
#define configASSERT(x)		assert(x)

#endif
