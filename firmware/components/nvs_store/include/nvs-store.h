#pragma once

#include <stddef.h>

#include "esp_err.h"

esp_err_t nvs_store_start(void);
esp_err_t nvs_store_set(const char* namespace_name, const char* key,
						const void* bytes, size_t length);
esp_err_t nvs_store_get(const char* namespace_name, const char* key,
						void* bytes, size_t* length);
esp_err_t nvs_store_erase(const char* namespace_name, const char* key);
void nvs_store_flush(void);
