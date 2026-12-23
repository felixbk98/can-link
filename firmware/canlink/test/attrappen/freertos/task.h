#pragma once
#define pdMS_TO_TICKS(x) (x)
#define pdTRUE 1
#define pdPASS 1
void vTaskDelay(int ms);
#define xTaskCreate(f, n, s, a, p, h) ((void)(f), pdPASS)
