// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host stand-in for task.h, for inputTaskTest only
#ifndef INPUT_STUB_TASK_H
#define INPUT_STUB_TASK_H

#include "FreeRTOS.h"

#define taskENTER_CRITICAL()	((void)0)
#define taskEXIT_CRITICAL()	((void)0)

TickType_t xTaskGetTickCount(void);
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks);
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, UBaseType_t prio, void *handle);

#endif
