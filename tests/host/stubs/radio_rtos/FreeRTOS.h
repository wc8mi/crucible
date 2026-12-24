// SPDX-License-Identifier: GPL-3.0-or-later
// Copyright (c) 2026 David Behnke
// Host stand-in for the FreeRTOS calls radio_task.c and input_task.c make, for radioTaskTest only: one thread, so the
// test itself keeps the queues, the locks are counted, not taken, and a critical section has nothing to keep out
#ifndef RADIO_RTOS_FREERTOS_H
#define RADIO_RTOS_FREERTOS_H

#include <stddef.h>
#include <stdint.h>

typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef void *QueueHandle_t, *SemaphoreHandle_t, *TaskHandle_t;

#define pdFALSE			0
#define pdTRUE			1
#define pdMS_TO_TICKS(ms)	(ms)
#define portMAX_DELAY		0xFFFFFFFFu
#define configASSERT(x)		((void)(x))
#define taskENTER_CRITICAL()	((void)0)
#define taskEXIT_CRITICAL()	((void)0)

QueueHandle_t xQueueCreate(unsigned len, unsigned size);
BaseType_t xQueueSend(QueueHandle_t q, const void *item, TickType_t wait);
BaseType_t xQueueReceive(QueueHandle_t q, void *item, TickType_t wait);
unsigned uxQueueMessagesWaiting(QueueHandle_t q);
SemaphoreHandle_t xSemaphoreCreateMutex(void);
BaseType_t xSemaphoreTake(SemaphoreHandle_t s, TickType_t wait);
BaseType_t xSemaphoreGive(SemaphoreHandle_t s);
TickType_t xTaskGetTickCount(void);
void vTaskDelayUntil(TickType_t *wake, TickType_t ticks);
void vTaskSuspendAll(void);
BaseType_t xTaskResumeAll(void);
BaseType_t xTaskCreate(void (*fn)(void *), const char *name, unsigned stack, void *arg, unsigned prio, TaskHandle_t *t);

#endif
