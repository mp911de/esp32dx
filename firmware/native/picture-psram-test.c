#include <stdio.h>
#include <stdlib.h>

#include "psram.h"

enum { TEXT = 16384, MIB = 1024 * 1024 };

static void require(int condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL psram: %s\n", message);
		exit(1);
	}
}

int main(void) {
	require(psram_take(PSRAM_TEXT, 1) == NULL,
			"memory was given before any budget was set");
	const size_t budgets[PSRAM_ITEMS] = {
		[PSRAM_GUEST] = 18 * MIB,
		[PSRAM_CANVAS] = 3 * MIB / 2 + PSRAM_HEADER,
		[PSRAM_PICTURE] = 7 * MIB,
		[PSRAM_SOUND] = 56465,
		[PSRAM_TEXT] = 2 * (TEXT + PSRAM_HEADER)};
	psram_budget(budgets);
	void* first = psram_take(PSRAM_TEXT, TEXT);
	void* second = psram_take(PSRAM_TEXT, TEXT);
	require(first != NULL && second != NULL, "two texts fit their budget");
	require(psram_size(first) == TEXT, "a block knows its size");
	require(psram_room(PSRAM_TEXT) == 0, "the claim counts block and header");
	require(psram_take(PSRAM_TEXT, 1) == NULL, "a third text was given");
	psram_give(PSRAM_TEXT, first);
	require(psram_room(PSRAM_TEXT) == TEXT + PSRAM_HEADER,
			"one block and its header are available again");
	first = psram_take(PSRAM_TEXT, TEXT);
	require(first != NULL, "a given back text was not reusable");
	for (int item = 0; item < PSRAM_ITEMS; item++) {
		void* added = psram_take((PsramItem)item, 4 * MIB);
		require(added == NULL || budgets[item] >= 4 * MIB + PSRAM_HEADER,
				"an added 4 MiB allocation passed a smaller budget");
		psram_give((PsramItem)item, added);
	}
	require(psram_claim(PSRAM_PICTURE, 5 * MIB), "HDMI frames fit");
	require(psram_room(PSRAM_PICTURE) == 2 * MIB &&
				!psram_claim(PSRAM_PICTURE, 2 * MIB + 1),
			"a snapshot cannot displace the local display");
	require(psram_claim(PSRAM_PICTURE, 2 * MIB),
			"snapshot fits remaining space");
	psram_release(PSRAM_PICTURE, 2 * MIB);
	require(psram_room(PSRAM_PICTURE) == 2 * MIB,
			"snapshot release preserves display frames");
	psram_release(PSRAM_PICTURE, 5 * MIB);
	require(psram_take(PSRAM_CANVAS, (size_t)-1) == NULL,
			"an overflowing size was given");
	psram_give(PSRAM_TEXT, first);
	psram_give(PSRAM_TEXT, second);
	printf(
		"picture-psram-test: per-item budgets refuse an added 4 MiB, a "
		"third text and an overflow; blocks return their claim; passed\n");
	return 0;
}
