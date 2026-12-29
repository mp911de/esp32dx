#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

enum {
	WIDEN_ACROSS = 320,
	WIDEN_DOWN = 200,
	WIDEN_TIMES = 3,
	WIDEN_LINE = WIDEN_ACROSS * WIDEN_TIMES,
	WIDEN_ROW_BYTES = WIDEN_LINE * WIDEN_TIMES * 2,
	WIDEN_ALIGNMENT = 64
};

_Static_assert(WIDEN_ROW_BYTES % WIDEN_ALIGNMENT == 0,
			   "every widened row starts a cache line");

esp_err_t pixel_widen_open(void);
bool pixel_widen_ready(void);
esp_err_t pixel_widen(const uint16_t* pixels, size_t stride, unsigned int top,
					  unsigned int rows, uint16_t* to);
void pixel_widen_close(void);
