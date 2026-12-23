#pragma once
#include <stdint.h>
typedef int nvs_handle_t; typedef int esp_err_t;
#define ESP_OK 0
#define NVS_READONLY 0
#define NVS_READWRITE 1
int nvs_open(const char *n, int m, nvs_handle_t *h); void nvs_close(nvs_handle_t h); int nvs_commit(nvs_handle_t h);
int nvs_get_u64(nvs_handle_t h, const char *k, uint64_t *v); int nvs_get_u32(nvs_handle_t h, const char *k, uint32_t *v); int nvs_get_u8(nvs_handle_t h, const char *k, uint8_t *v);
int nvs_set_u64(nvs_handle_t h, const char *k, uint64_t v); int nvs_set_u32(nvs_handle_t h, const char *k, uint32_t v); int nvs_set_u8(nvs_handle_t h, const char *k, uint8_t v);
