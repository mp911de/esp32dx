#pragma once

#include <stdlib.h>

enum { MALLOC_CAP_8BIT = 1 << 2, MALLOC_CAP_SPIRAM = 1 << 10 };

static inline void* heap_caps_malloc(size_t size, unsigned int caps) {
	(void)caps;
	return malloc(size);
}

static inline void heap_caps_free(void* memory) { free(memory); }

static inline size_t heap_caps_get_largest_free_block(unsigned int caps) {
	(void)caps;
	return 0;
}

static inline size_t heap_caps_get_free_size(unsigned int caps) {
	(void)caps;
	return 0;
}

static inline size_t heap_caps_get_total_size(unsigned int caps) {
	(void)caps;
	return 0;
}
