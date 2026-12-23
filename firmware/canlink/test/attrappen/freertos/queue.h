#pragma once
typedef void *QueueHandle_t;
#define xQueueCreate(n, g) ((void *)1)
#define xQueueSend(q, p, t) ((void)(q), (void)(p), pdTRUE)
#define xQueueReceive(q, p, t) ((void)(q), (void)(p), 0)
