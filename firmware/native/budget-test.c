#include <stdio.h>

#include "memory-budget.h"

int main(void) {
	const size_t picture = BUDGET_PICTURE(BUDGET_FIRMWARE_LIMIT);
	const size_t jpeg = SERVICE_SCREEN_PICTURE_BYTES(1024, 768) + 4096 +
						SERVICE_SCREEN_SLACK_BYTES;
	if (BUDGET_INTERNAL_STACKS != 44U * 1024U + BUDGET_CAPTURE_TASKS * 6144U ||
		BUDGET_GUEST_MEMORY_MB != 16 ||
		BUDGET_CANVAS != 1024 * 768 * 2 + PSRAM_HEADER ||
		BUDGET_FIXED + BUDGET_FIRMWARE_LIMIT + BUDGET_DISPLAY + jpeg >
			BUDGET_DEVICE) {
		fprintf(
			stderr,
			"FAIL 16 MiB guest, local display and packed JPEG do not fit\n");
		return 1;
	}
	printf(
		"budget: %u MiB guest, %zu bytes after largest display, packed JPEG "
		"needs %zu\n",
		(unsigned)BUDGET_GUEST_MEMORY_MB, picture - BUDGET_DISPLAY, jpeg);
	return 0;
}
