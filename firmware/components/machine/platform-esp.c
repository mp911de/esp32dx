#include <stdlib.h>

#include "allocation.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "machine.h"

_Noreturn void machine_core_abort(void);
void pcmalloc_init(void* ptr, long len);

uint64_t machine_clock_us(void) { return (uint64_t)esp_timer_get_time(); }

void machine_clock_wait(uint64_t due_us) {
	const uint64_t now_us = machine_clock_us();
	if (due_us >= now_us + 1000ULL * portTICK_PERIOD_MS) {
		vTaskDelay(
			(TickType_t)((due_us - now_us) / (1000ULL * portTICK_PERIOD_MS)));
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
