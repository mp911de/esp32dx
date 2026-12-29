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
	PSRAM_JOB,
	PSRAM_PREBOOT,
	PSRAM_TRANSFER,
	PSRAM_TRANSLATION,
	PSRAM_ITEMS
} PsramItem;

typedef struct {
	void* (*lend)(size_t* bytes);
	void (*take_back)(void);
} PsramLender;

typedef enum {
	PSRAM_LOAN_GIVEN,
	PSRAM_LOAN_BUSY,
	PSRAM_LOAN_REFUSED
} PsramLoan;

void psram_budget(const size_t budgets[PSRAM_ITEMS]);
void psram_lender(PsramLender lender);
PsramLoan psram_borrow(void);
void psram_return(void);
bool psram_claim(PsramItem item, size_t bytes);
void psram_release(PsramItem item, size_t bytes);
void* psram_take(PsramItem item, size_t bytes);
void psram_give(PsramItem item, void* memory);
size_t psram_size(const void* memory);
size_t psram_room(PsramItem item);
size_t psram_largest(void);
size_t psram_free(void);
size_t psram_total(void);
