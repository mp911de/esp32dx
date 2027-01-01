#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_cache.h"
#include "sdkconfig.h"

static inline esp_err_t pixel_sync(const uint16_t* pixels, size_t count,
								   int flags) {
	const uintptr_t line = CONFIG_CACHE_L2_CACHE_LINE_SIZE;
	const uintptr_t first = (uintptr_t)pixels & ~(line - 1U);
	const uintptr_t end =
		((uintptr_t)(pixels + count) + line - 1U) & ~(line - 1U);
	return esp_cache_msync((void*)first, end - first, flags);
}
