#include <stdlib.h>

#include "allocation.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "machine.h"
#include "pacing.h"

_Noreturn void machine_core_abort(void);
void pcmalloc_init(void* ptr, long len);

uint64_t machine_clock_us(void) { return (uint64_t)esp_timer_get_time(); }

void machine_clock_wait(uint64_t due_us) {
	static MachinePacing pacing;
	const uint64_t ticks = machine_pacing_wait(
		&pacing, machine_clock_us(), due_us, 1000ULL * portTICK_PERIOD_MS);
	if (ticks != 0) {
		vTaskDelay((TickType_t)ticks);
	}
}

uint32_t get_uticks(void) {
	uint64_t us = 0;
	return (uint32_t)(machine_guest_us(&us) ? us : machine_clock_us());
}

void* pcmalloc(long size) { return machine_malloc((size_t)size); }

void pcmalloc_init(void* ptr, long len) {
	(void)ptr;
	(void)len;
}
