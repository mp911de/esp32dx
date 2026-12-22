#include "psram.h"

#include <stdatomic.h>
#include <stdint.h>

#include "esp_heap_caps.h"
#include "multi_heap.h"

enum { CAPS = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, HEADER = PSRAM_HEADER };

static size_t limits[PSRAM_ITEMS];
static atomic_size_t claimed[PSRAM_ITEMS];
static PsramLender owner;
static atomic_bool borrowed;
static multi_heap_handle_t job;
static void* own_region;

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

void psram_lender(PsramLender lender) { owner = lender; }

PsramLoan psram_borrow(void) {
	bool idle = false;
	if (!atomic_compare_exchange_strong(&borrowed, &idle, true)) {
		return PSRAM_LOAN_BUSY;
	}
	size_t bytes = limits[PSRAM_JOB];
	if (owner.lend == NULL && bytes > 0) {
		own_region = heap_caps_aligned_alloc(HEADER, bytes, CAPS);
	}
	void* region = owner.lend != NULL ? owner.lend(&bytes) : own_region;
	if (region == NULL) {
		atomic_store(&borrowed, false);
		return PSRAM_LOAN_REFUSED;
	}
	atomic_store(&claimed[PSRAM_JOB], 0);
	job = multi_heap_register(region, bytes);
	return PSRAM_LOAN_GIVEN;
}

void psram_return(void) {
	job = NULL;
	if (own_region != NULL) {
		heap_caps_free(own_region);
		own_region = NULL;
	} else {
		owner.take_back();
	}
	atomic_store(&borrowed, false);
}

void* psram_take(PsramItem item, size_t bytes) {
	if (bytes > SIZE_MAX - HEADER || (item == PSRAM_JOB && job == NULL) ||
		!psram_claim(item, bytes + HEADER)) {
		return NULL;
	}
	size_t* block = item == PSRAM_JOB
						? multi_heap_aligned_alloc(job, bytes + HEADER, HEADER)
						: heap_caps_aligned_alloc(HEADER, bytes + HEADER, CAPS);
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
		if (item == PSRAM_JOB) {
			multi_heap_free(job, block);
		} else {
			heap_caps_free(block);
		}
	}
}

size_t psram_size(const void* memory) {
	return *(const size_t*)((const unsigned char*)memory - HEADER);
}

size_t psram_room(PsramItem item) {
	if (item == PSRAM_JOB) {
		multi_heap_info_t info = {0};
		if (job != NULL) {
			multi_heap_get_info(job, &info);
		}
		return info.largest_free_block;
	}
	const size_t used = atomic_load(&claimed[item]);
	return used < limits[item] ? limits[item] - used : 0;
}

size_t psram_largest(void) { return heap_caps_get_largest_free_block(CAPS); }

size_t psram_free(void) { return heap_caps_get_free_size(CAPS); }

size_t psram_total(void) { return heap_caps_get_total_size(CAPS); }
