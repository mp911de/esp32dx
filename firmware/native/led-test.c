#include "led.h"

#include <stdio.h>
#include <string.h>

typedef struct {
	const char* what;
	const char* ticks;
	const char* shown;
	unsigned accesses;
} Case;

static const Case CASES[] = {
	{"the Pre-boot screen or a stopped Guest keeps it off, access or not",
	 "pPpP", "....", 0},
	{"a running Guest without access keeps it on", "rrrr", "####", 0},
	{"one access darkens it for one tick", "rRrr", "#.##", 1},
	{"continuous access alternates and never darkens two ticks in a row",
	 "rRRRRr", "#.#.##", 4},
	{"access right at the start shows at once", "RRrR", ".##.", 3},
	{"a stop in the middle of access is off, and the next access shows",
	 "rRPRr", "#...#", 2},
};

int main(void) {
	int failed = 0;
	for (size_t index = 0; index < sizeof(CASES) / sizeof(CASES[0]); index++) {
		const Case* tested = &CASES[index];
		LedMemory memory = {0};
		char shown[16] = "";
		for (size_t tick = 0; tested->ticks[tick] != '\0'; tick++) {
			const char input = tested->ticks[tick];
			shown[tick] = led_tick(&memory, input == 'r' || input == 'R',
								   input == 'R' || input == 'P')
							  ? '#'
							  : '.';
		}
		if (strcmp(shown, tested->shown) == 0 &&
			memory.accesses == tested->accesses) {
			printf("ok   led: %s, %s gives %s and %u accesses\n", tested->what,
				   tested->ticks, shown, memory.accesses);
		} else {
			printf("FAIL led: %s, %s gives %s and %u accesses, not %s and %u\n",
				   tested->what, tested->ticks, shown, memory.accesses,
				   tested->shown, tested->accesses);
			failed = 1;
		}
	}
	return failed;
}
