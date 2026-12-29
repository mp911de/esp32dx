#pragma once

#include <stdint.h>

#include "esp_err.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

enum { BLOCK_COPIES = 8 };

typedef struct {
	const uint16_t* from;
	unsigned int from_stride;
	uint16_t* to;
	unsigned int to_stride;
	unsigned int width;
	unsigned int height;
} BlockCopy;

esp_err_t block_copy_open(SemaphoreHandle_t done);
esp_err_t block_copy_start(const BlockCopy* copies, unsigned int count);
void block_copy_close(void);
