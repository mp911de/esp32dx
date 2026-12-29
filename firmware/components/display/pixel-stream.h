#pragma once

#include "esp_err.h"
#include "hal/dma_types.h"

typedef dma_descriptor_align8_t PixelItem;

esp_err_t pixel_stream_open(const void* program);
esp_err_t pixel_stream_run(PixelItem* reads, PixelItem* writes,
						   const PixelItem* last_write);
void pixel_stream_close(void);
