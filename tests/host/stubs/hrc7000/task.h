// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// Copyright (c) 2026 David Behnke
// Host stand-in for task.h, for hrc7000HandoffTest only (the test defines these)
#ifndef HRC7000_STUB_TASK_H
#define HRC7000_STUB_TASK_H
#include <stddef.h>
#include "FreeRTOS.h"

int xTaskCreate(void (*fn)(void *), const char *name, int stack, void *arg, int priority, TaskHandle_t *out);
void xTaskNotify(TaskHandle_t t, uint32_t value, int action);
void xTaskNotifyFromISR(TaskHandle_t t, uint32_t value, int action, BaseType_t *woken);
int xTaskNotifyWait(uint32_t clear_in, uint32_t clear_out, uint32_t *value, TickType_t limit);
void xTaskNotifyGive(TaskHandle_t t);
void vTaskNotifyGiveFromISR(TaskHandle_t t, BaseType_t *woken);
void vTaskDelay(TickType_t ticks);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
uint32_t ulTaskNotifyTake(BaseType_t clear, TickType_t ticks);
void *pvPortMalloc(size_t n);
void vPortFree(void *p);

#endif
