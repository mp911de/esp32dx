#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "input.h"

enum { CODES = 256, SOURCES = 32 };

static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static uint32_t key_sources[CODES];

void input_key_state_init(void) {
	if (lock == NULL) {
		lock = xSemaphoreCreateMutexStatic(&lock_memory);
	}
}

void input_merge_key_event(unsigned source, InputKey* key, void* context,
						   int code, bool down) {
	if (lock == NULL || code < 0 || code >= CODES || source >= SOURCES) {
		key(context, code, down);
		return;
	}
	const uint32_t bit = 1U << source;
	xSemaphoreTake(lock, portMAX_DELAY);
	key_sources[code] =
		down ? key_sources[code] | bit : key_sources[code] & ~bit;
	if (down || key_sources[code] == 0) {
		key(context, code, down);
	}
	xSemaphoreGive(lock);
}
