#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SPLASH_RUN_MS = 1400, SPLASH_YEARS = 33 };

unsigned splash_years(uint32_t elapsed_ms, bool finished);
void splash_draw(unsigned years, uint16_t* pixels, size_t stride);
