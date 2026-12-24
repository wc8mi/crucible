// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Host stand-in for task.h, for radioTaskTest and inputMarkTest only
#ifndef RADIO_TASK_STUB_TASK_H
#define RADIO_TASK_STUB_TASK_H

#include "FreeRTOS.h"

typedef void (*TaskFunction_t)(void *);
#define taskENTER_CRITICAL()	((void)0)
#define taskEXIT_CRITICAL()	((void)0)
TickType_t xTaskGetTickCount(void);
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
BaseType_t xTaskCreate(void (*task)(void *), const char *name, uint32_t stack, void *arg, UBaseType_t priority, void *handle);

#endif
