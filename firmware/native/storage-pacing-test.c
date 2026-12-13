#include <stdio.h>

#include "pacing.h"

static int require(int condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL pacing: %s\n", message);
		return 1;
	}
	return 0;
}

int main(void) {
	MachinePacing pacing = {0};
	if (require(machine_pacing_wait(&pacing, 0, 64, 1000) == 0,
				"sub-tick Guest deadline blocked") ||
		require(machine_pacing_wait(&pacing, 1000, 3000, 1000) == 2,
				"ahead-of-clock pacing changed") ||
		require(machine_pacing_wait(&pacing, 10999, 9000, 1000) == 0,
				"late Guest yielded before its budget") ||
		require(machine_pacing_wait(&pacing, 11000, 9000, 1000) == 1,
				"late Guest did not unblock the idle task") ||
		require(machine_pacing_wait(&pacing, 12000, 9000, 1000) == 0,
				"late Guest blocked every slice")) {
		return 1;
	}
	unsigned yields = 0;
	for (uint64_t now_us = 12000; now_us < 5000000; now_us += 64) {
		yields += machine_pacing_wait(&pacing, now_us, 0, 1000) != 0;
	}
	if (require(yields >= 490, "sustained overload starved idle task")) {
		return 1;
	}
	puts("PASS pacing: ahead-clock timing retained and overloaded Guest yields within 10ms.");
	return 0;
}
