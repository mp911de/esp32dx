#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	SPLASH_WAIT_MS = 1000,
	SPLASH_RUN_MS = 6000,
	SPLASH_HOLD_MS = 500,
	SPLASH_YEARS = 33
};

unsigned splash_years(uint32_t elapsed_ms, bool finished);
void splash_draw(unsigned years, uint16_t* pixels, size_t stride);
