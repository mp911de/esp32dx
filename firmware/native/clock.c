#include <time.h>

#include "machine.h"

static uint64_t guest_ticks;

uint64_t machine_clock_us(void) { return guest_ticks; }

void machine_clock_wait(uint64_t due_us) {
	if (due_us > guest_ticks) {
		guest_ticks = due_us;
	}
}

time_t native_time(time_t* result) {
	time_t seconds = (time_t)(946684800 + guest_ticks / 1000000);
	if (result != NULL) {
		*result = seconds;
	}
	return seconds;
}

static uint64_t guest_now(void) {
	uint64_t us = 0;
	return machine_guest_us(&us) ? us : guest_ticks;
}

int native_clock_gettime(clockid_t clock_id, struct timespec* result) {
	(void)clock_id;
	const uint64_t now = guest_now();
	result->tv_sec = (time_t)(now / 1000000);
	result->tv_nsec = (long)(now % 1000000) * 1000;
	return 0;
}

uint32_t get_uticks(void) { return (uint32_t)guest_now(); }
