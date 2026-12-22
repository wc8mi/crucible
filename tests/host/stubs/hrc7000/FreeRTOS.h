// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Host stand-in for FreeRTOS.h, for hrc7000HandoffTest only: the scheduler is the test's (a task that runs when the test
// steps it), so dmr_rfburst.c and dmr_glue.c compile as they are
#ifndef HRC7000_STUB_FREERTOS_H
#define HRC7000_STUB_FREERTOS_H
#include <stdint.h>

#define configMAX_PRIORITIES	7
#define pdTRUE			1
#define pdFALSE			0
#define portMAX_DELAY		UINT32_MAX
#define pdMS_TO_TICKS(x)	(x)
#define portYIELD_FROM_ISR(x)	((void)(x))
#define eSetBits		0
typedef unsigned TickType_t;
typedef int BaseType_t;
typedef void *TaskHandle_t;

#endif
