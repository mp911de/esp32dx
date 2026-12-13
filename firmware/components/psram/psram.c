#include "psram.h"

#include <stdatomic.h>
#include <stdint.h>

#include "esp_heap_caps.h"

enum { CAPS = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, HEADER = PSRAM_HEADER };

static size_t limits[PSRAM_ITEMS];
static atomic_size_t claimed[PSRAM_ITEMS];

void psram_budget(const size_t budgets[PSRAM_ITEMS]) {
	for (int item = 0; item < PSRAM_ITEMS; item++) {
		limits[item] = budgets[item];
	}
}

bool psram_claim(PsramItem item, size_t bytes) {
	size_t used = atomic_load(&claimed[item]);
	do {
		if (bytes > limits[item] || used > limits[item] - bytes) {
			return false;
		}
	} while (
		!atomic_compare_exchange_weak(&claimed[item], &used, used + bytes));
	return true;
}

void psram_release(PsramItem item, size_t bytes) {
	atomic_fetch_sub(&claimed[item], bytes);
}

void* psram_take(PsramItem item, size_t bytes) {
	if (bytes > SIZE_MAX - HEADER || !psram_claim(item, bytes + HEADER)) {
		return NULL;
	}
	size_t* block = heap_caps_malloc(bytes + HEADER, CAPS);
	if (block == NULL) {
		psram_release(item, bytes + HEADER);
		return NULL;
	}
	block[0] = bytes;
	return (unsigned char*)block + HEADER;
}

void psram_give(PsramItem item, void* memory) {
	if (memory != NULL) {
		void* block = (unsigned char*)memory - HEADER;
		psram_release(item, *(size_t*)block + HEADER);
		heap_caps_free(block);
	}
}

size_t psram_size(const void* memory) {
	return *(const size_t*)((const unsigned char*)memory - HEADER);
}

size_t psram_claimed(PsramItem item) { return atomic_load(&claimed[item]); }

size_t psram_room(PsramItem item) {
	const size_t used = atomic_load(&claimed[item]);
	return used < limits[item] ? limits[item] - used : 0;
}

size_t psram_largest(void) { return heap_caps_get_largest_free_block(CAPS); }

size_t psram_free(void) { return heap_caps_get_free_size(CAPS); }
