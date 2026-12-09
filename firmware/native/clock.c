#include "platform.h"

static uint64_t guest_ticks;

uint64_t guest_time_us(void) { return guest_ticks; }

void guest_clock_step(void) { guest_ticks += GUEST_STEP_US; }

time_t native_time(time_t* result) {
	time_t seconds = (time_t)(946684800 + guest_ticks / 1000000);
	if (result != NULL) {
		*result = seconds;
	}
	return seconds;
}

int native_clock_gettime(clockid_t clock_id, struct timespec* result) {
	(void)clock_id;
	result->tv_sec = (time_t)(guest_ticks / 1000000);
	result->tv_nsec = (long)(guest_ticks % 1000000) * 1000;
	return 0;
}

uint32_t get_uticks(void) { return (uint32_t)guest_ticks; }
