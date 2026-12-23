#pragma once
#include <stddef.h>
typedef int nvs_handle_t;
typedef int esp_err_t;
enum {ESP_OK, ESP_ERR_NVS_NOT_FOUND, NVS_READONLY, NVS_READWRITE, FAILURE};
int nvs_open(const char *space, int mode, nvs_handle_t *h);
int nvs_set_blob(nvs_handle_t h, const char *key, const void *data, size_t n);
int nvs_get_blob(nvs_handle_t h, const char *key, void *data, size_t *n);
int nvs_commit(nvs_handle_t h);
int nvs_erase_key(nvs_handle_t h, const char *key);
void nvs_close(nvs_handle_t h);
