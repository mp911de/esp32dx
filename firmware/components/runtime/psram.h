#pragma once

#include <stdbool.h>
#include <stddef.h>

enum { PSRAM_HEADER = 16 };

typedef enum {
	PSRAM_GUEST,
	PSRAM_CANVAS,
	PSRAM_PICTURE,
	PSRAM_SOUND,
	PSRAM_CAPTURE,
	PSRAM_TEXT,
	PSRAM_EXCHANGE,
	PSRAM_ARCHIVE,
	PSRAM_PREBOOT,
	PSRAM_TRANSFER,
	PSRAM_ITEMS
} PsramItem;

void psram_budget(const size_t budgets[PSRAM_ITEMS]);
bool psram_claim(PsramItem item, size_t bytes);
void psram_release(PsramItem item, size_t bytes);
void* psram_take(PsramItem item, size_t bytes);
void psram_give(PsramItem item, void* memory);
size_t psram_size(const void* memory);
size_t psram_room(PsramItem item);
size_t psram_largest(void);
size_t psram_free(void);
size_t psram_total(void);
