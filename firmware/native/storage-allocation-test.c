#include <malloc/malloc.h>
#include <setjmp.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "allocation.h"

static jmp_buf recovery;
static unsigned failures;
static bool completed;

_Noreturn void machine_core_abort(void);

_Noreturn void machine_core_abort(void) { longjmp(recovery, 1); }

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL allocation recovery: %s\n", message);
		exit(1);
	}
}

static void construct(void) {
	unsigned char* first = machine_malloc(64);
	memset(first, 0x5a, 64);
	unsigned char* second = machine_calloc(16, 4);
	for (size_t byte = 0; byte < 64; byte++) {
		require(second[byte] == 0, "calloc did not clear memory");
	}
	char* name = machine_strdup("Disk image");
	require(strcmp(name, "Disk image") == 0, "strdup lost contents");
	first = machine_realloc(first, 128);
	for (size_t byte = 0; byte < 64; byte++) {
		require(first[byte] == 0x5a, "realloc lost existing bytes");
	}
	machine_free(second);
	require(machine_allocation_count() == 2,
			"free/realloc left wrong construction ownership");
	completed = true;
}

int main(void) {
	malloc_statistics_t before;
	malloc_statistics_t after;
	void* warmup = malloc(128);
	free(warmup);
	for (int allowed = 0; allowed <= 5; allowed++) {
		malloc_zone_statistics(NULL, &before);
		machine_allocation_fail_after(allowed);
		completed = false;
		if (setjmp(recovery) == 0) {
			machine_allocations_begin();
			construct();
		} else {
			failures++;
		}
		require(completed == (allowed == 5),
				"wrong allocation failure boundary");
		machine_allocations_rollback();
		malloc_zone_statistics(NULL, &after);
		require(after.size_in_use == before.size_in_use,
				"rollback did not return heap bytes");
		require(machine_allocation_count() == 0,
				"construction memory remained after rollback");
	}
	require(failures == 5, "not every allocation failure was exercised");
	machine_allocation_fail_after(-1);
	machine_allocations_begin();
	if (setjmp(recovery) == 0) {
		for (size_t index = 0; index <= 256; index++) {
			(void)machine_malloc(1);
		}
		require(false, "construction record limit did not fail safely");
	}
	machine_allocations_rollback();
	require(machine_allocation_count() == 0,
			"record-limit rollback leaked ownership");
	malloc_zone_statistics(NULL, &before);
	machine_allocations_begin();
	void* retained = machine_malloc(32);
	machine_allocations_commit();
	require(machine_allocation_count() == 0,
			"commit retained temporary records");
	machine_free(retained);
	malloc_zone_statistics(NULL, &after);
	require(after.size_in_use == before.size_in_use,
			"commit did not release the rollback table");
	(void)puts(
		"PASS allocation recovery: every failure boundary, realloc, free, "
		"record limit and commit.");
	return 0;
}
