#include "allocation.h"

#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif
#if defined(ESP_PLATFORM) && !defined(CONFIG_IDF_TARGET_LINUX)
#include "machine.h"
#include "psram.h"

static void* reserved_ram;

bool machine_reserve_ram(size_t bytes) {
	reserved_ram = psram_take(PSRAM_GUEST, bytes);
	return reserved_ram != NULL;
}

void machine_release_unused_ram(void) {
	psram_give(PSRAM_GUEST, reserved_ram);
	reserved_ram = NULL;
}

static void* raw_malloc(size_t size) {
	if (reserved_ram != NULL && psram_size(reserved_ram) == size) {
		void* memory = reserved_ram;
		reserved_ram = NULL;
		return memory;
	}
	return psram_take(PSRAM_GUEST, size);
}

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
typedef struct {
	size_t count;
	void* blocks[RECORDS];
} ConstructionAllocations;

static ConstructionAllocations* allocations;
_Noreturn void machine_core_abort(void);

#ifdef MACHINE_ALLOCATION_TEST
static int remaining = -1;
size_t machine_allocation_count(void) {
	return allocations ? allocations->count : 0;
}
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
#else
static bool inject_failure(void) { return false; }
#endif

void machine_allocations_begin(void) {
	allocations = machine_malloc(sizeof(*allocations));
	allocations->count = 0;
}

void machine_allocations_commit(void) {
	raw_free(allocations);
	allocations = NULL;
}

void machine_allocations_rollback(void) {
	while (allocations && allocations->count != 0) {
		raw_free(allocations->blocks[--allocations->count]);
	}
	machine_allocations_commit();
}

static void remember(void* ptr) {
	if (allocations == NULL || ptr == NULL) {
		return;
	}
	if (allocations->count == RECORDS) {
		raw_free(ptr);
		machine_core_abort();
	}
	allocations->blocks[allocations->count++] = ptr;
}

static void** locate(const void* ptr) {
	if (!allocations) {
		return NULL;
	}
	for (size_t index = 0; index < allocations->count; index++) {
		if (allocations->blocks[index] == ptr) {
			return &allocations->blocks[index];
		}
	}
	return NULL;
}

void* machine_try_malloc(size_t size) {
	if (allocations && allocations->count == RECORDS) {
		return NULL;
	}
	void* memory = inject_failure() ? NULL : raw_malloc(size);
	remember(memory);
	return memory;
}

void* machine_malloc(size_t size) {
	void* memory = machine_try_malloc(size);
	if (memory == NULL && size != 0) {
		machine_core_abort();
	}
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
	void** record = locate(ptr);
	if (record) {
		*record = allocations->blocks[--allocations->count];
	}
	raw_free(ptr);
}

void* machine_realloc(void* ptr, size_t size) {
	if (size == 0) {
		machine_free(ptr);
		return NULL;
	}
	void** record = locate(ptr);
	void* memory = inject_failure() ? NULL : raw_realloc(ptr, size);
	if (memory == NULL) {
		machine_core_abort();
	}
	if (record) {
		*record = memory;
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
