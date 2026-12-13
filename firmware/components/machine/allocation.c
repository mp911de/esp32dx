#include "allocation.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_LINUX)
#include "psram.h"

static void* raw_malloc(size_t size) { return psram_take(PSRAM_GUEST, size); }

static void raw_free(void* ptr) { psram_give(PSRAM_GUEST, ptr); }

static void* raw_realloc(void* ptr, size_t size) {
	void* memory = psram_take(PSRAM_GUEST, size);
	if (memory != NULL && ptr != NULL) {
		const size_t kept = psram_size(ptr);
		memcpy(memory, ptr, kept < size ? kept : size);
		psram_give(PSRAM_GUEST, ptr);
	}
	return memory;
}
#else
static void* raw_malloc(size_t size) { return malloc(size); }

static void raw_free(void* ptr) { free(ptr); }

static void* raw_realloc(void* ptr, size_t size) { return realloc(ptr, size); }
#endif

enum { RECORDS = 256 };
static void* allocations[RECORDS];
static size_t count;
static bool active;
_Noreturn void machine_core_abort(void);

#ifdef MACHINE_ALLOCATION_TEST
static int remaining = -1;
void machine_allocation_fail_after(int allowed) { remaining = allowed; }
static bool inject_failure(void) {
	if (remaining < 0) {
		return false;
	}
	if (remaining == 0) {
		return true;
	}
	remaining--;
	return false;
}
#endif

void machine_allocations_begin(void) {
	count = 0;
	active = true;
}

void machine_allocations_commit(void) {
	count = 0;
	active = false;
}

void machine_allocations_rollback(void) {
	while (count != 0) {
		raw_free(allocations[--count]);
	}
	active = false;
}

size_t machine_allocation_count(void) { return count; }

static void remember(void* ptr) {
	if (!active || ptr == NULL) {
		return;
	}
	if (count == RECORDS) {
		raw_free(ptr);
		machine_core_abort();
	}
	allocations[count++] = ptr;
}

static size_t locate(const void* ptr) {
	for (size_t index = 0; index < count; index++) {
		if (allocations[index] == ptr) {
			return index;
		}
	}
	return count;
}

void* machine_malloc(size_t size) {
	void* memory = NULL;
#ifdef MACHINE_ALLOCATION_TEST
	if (!inject_failure()) {
#endif
		memory = raw_malloc(size);
#ifdef MACHINE_ALLOCATION_TEST
	}
#endif
	if (memory == NULL && size != 0) {
		machine_core_abort();
	}
	remember(memory);
	return memory;
}

void* machine_calloc(size_t number, size_t size) {
	if (number != 0 && size > SIZE_MAX / number) {
		machine_core_abort();
	}
	const size_t bytes = number * size;
	void* memory = machine_malloc(bytes);
	if (memory != NULL) {
		memset(memory, 0, bytes);
	}
	return memory;
}

void machine_free(void* ptr) {
	const size_t index = locate(ptr);
	if (index < count) {
		allocations[index] = allocations[--count];
	}
	raw_free(ptr);
}

void* machine_realloc(void* ptr, size_t size) {
	const size_t index = locate(ptr);
	if (size == 0) {
		machine_free(ptr);
		return NULL;
	}
	void* memory = NULL;
#ifdef MACHINE_ALLOCATION_TEST
	if (!inject_failure()) {
#endif
		memory = raw_realloc(ptr, size);
#ifdef MACHINE_ALLOCATION_TEST
	}
#endif
	if (memory == NULL) {
		machine_core_abort();
	}
	if (index < count) {
		allocations[index] = memory;
	} else {
		remember(memory);
	}
	return memory;
}

char* machine_strdup(const char* text) {
	const size_t size = strlen(text) + 1;
	char* copy = machine_malloc(size);
	memcpy(copy, text, size);
	return copy;
}
