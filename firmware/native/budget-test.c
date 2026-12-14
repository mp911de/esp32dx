#include <stdio.h>
#include <stdlib.h>

#include "memory-budget.h"

int main(void) {
	const double mib = 1024.0 * 1024.0;
	printf(
		"budget %d MiB Guest: fixed %.2f MiB with a counted reserve of %zu "
		"B, outputs %s, total %.2f of %d MiB\n",
		BUDGET_GUEST_MEMORY_MB, (double)BUDGET_FIXED / mib,
		(size_t)BUDGET_RESERVE,
		BUDGET_DESKTOP_FITS && BUDGET_DISPLAY_FITS
			? "Remote desktop and local display"
		: BUDGET_DESKTOP_FITS ? "Remote desktop only"
		: BUDGET_DISPLAY_FITS ? "local display only"
							  : "none",
		(double)BUDGET_TOTAL / mib, BUDGET_DEVICE_PSRAM_MB);
	if (BUDGET_DESKTOP_FITS != EXPECT_DESKTOP ||
		BUDGET_DISPLAY_FITS != EXPECT_DISPLAY) {
		fprintf(stderr, "FAIL budget: the outputs of a %d MiB Guest changed\n",
				BUDGET_GUEST_MEMORY_MB);
		return 1;
	}
	return 0;
}
