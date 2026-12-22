#pragma once

#include <stddef.h>

void machine_allocations_begin(void);
void machine_allocations_commit(void);
void machine_allocations_rollback(void);
void* machine_try_malloc(size_t size);
void* machine_malloc(size_t size);
void* machine_calloc(size_t number, size_t size);
void* machine_realloc(void* ptr, size_t size);
void machine_free(void* ptr);
char* machine_strdup(const char* text);
#ifdef MACHINE_ALLOCATION_TEST
size_t machine_allocation_count(void);
void machine_allocation_fail_after(int allowed);
#endif
