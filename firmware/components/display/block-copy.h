#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_private/dma2d.h"

enum { BLOCK_COPIES = 24, BLOCK_COPY_TIMEOUT_MS = 100 };

typedef struct {
	const uint16_t* from;
	unsigned int from_stride;
	uint16_t* to;
	unsigned int to_stride;
	unsigned int width;
	unsigned int height;
} BlockCopy;

void block_copy_prepare(dma2d_channel_handle_t channel, int peripheral,
						uint32_t burst);
esp_err_t block_copy_open(void);
esp_err_t block_copy_start(const BlockCopy* copies, unsigned int count);
bool block_copy_pending(void);
esp_err_t block_copy_hold(void);
void block_copy_release(void);
bool block_copy_wait(unsigned int timeout_ms);
void block_copy_close(void);
