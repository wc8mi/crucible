// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// The FreeRTOS calls core/input/input_task.c makes, for keyOrderTest.c, which defines them
#ifndef INPUT_RTOS_FREERTOS_H
#define INPUT_RTOS_FREERTOS_H

#include <assert.h>
#include <stdint.h>

typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef void *QueueHandle_t;

#define pdTRUE			1
#define pdFALSE			0
#define portMAX_DELAY		UINT32_MAX
#define pdMS_TO_TICKS(ms)	((TickType_t)(ms))
#define configASSERT(x)		assert(x)

void fake_critical(int step);
#define taskENTER_CRITICAL()	fake_critical(1)
#define taskEXIT_CRITICAL()	fake_critical(-1)

void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
TickType_t xTaskGetTickCount(void);
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks);
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, void *handle);
QueueHandle_t xQueueCreate(unsigned len, unsigned size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);
unsigned uxQueueMessagesWaiting(QueueHandle_t q);

#endif
