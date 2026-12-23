#pragma once
#define portMAX_DELAY 0
typedef int SemaphoreHandle_t;
#define xSemaphoreCreateMutex() 1
#define xSemaphoreTake(s, t) ((void)(s), pdTRUE)
#define xSemaphoreGive(s) ((void)(s))
