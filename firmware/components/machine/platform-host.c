#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "machine.h"

uint64_t machine_clock_us(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000 + (uint64_t)now.tv_nsec / 1000;
}

void machine_clock_wait(uint64_t due_us) {
	uint64_t now = machine_clock_us();
	uint64_t tick_us = 1000ULL * portTICK_PERIOD_MS;
	if (due_us >= now + tick_us) {
		vTaskDelay((TickType_t)((due_us - now) / tick_us));
	}
}

uint32_t get_uticks(void) {
	uint64_t us = 0;
	return (uint32_t)(machine_guest_us(&us) ? us : machine_clock_us());
}
