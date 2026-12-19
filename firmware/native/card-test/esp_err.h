#pragma once

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

typedef int esp_err_t;

enum {
	ESP_OK = 0,
	ESP_FAIL = -1,
	ESP_ERR_NOT_FOUND = 0x105,
	ESP_ERR_INVALID_CRC = 0x109
};
