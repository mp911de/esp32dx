#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "input.h"

enum { CODES = 256, SOURCES = 32 };

static StaticSemaphore_t lock_memory;
static SemaphoreHandle_t lock;
static uint32_t key_sources[CODES];
static uint8_t mouse_buttons[SOURCES];

static unsigned all_buttons(void) {
	unsigned buttons = 0;
	for (unsigned source = 0; source < SOURCES; source++) {
		buttons |= mouse_buttons[source];
	}
	return buttons;
}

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

void input_merge_mouse_event(unsigned source, InputMove* move, void* context,
							 int dx, int dy, int wheel, unsigned buttons) {
	if (lock == NULL || source >= SOURCES) {
		move(context, dx, dy, wheel, buttons);
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	mouse_buttons[source] = (uint8_t)buttons;
	move(context, dx, dy, wheel, all_buttons());
	xSemaphoreGive(lock);
}

bool input_try_key_event(unsigned source, InputTryKey* key, int code,
						 bool down) {
	const uint32_t bit = 1U << source;
	if (xSemaphoreTake(lock, 0) != pdTRUE) {
		return false;
	}
	const uint32_t others = key_sources[code] & ~bit;
	const bool taken = (!down && others != 0) || key(code, down);
	if (taken) {
		key_sources[code] = down ? others | bit : others;
	}
	xSemaphoreGive(lock);
	return taken;
}

bool input_try_mouse_event(unsigned source, InputTryMove* move, int dx, int dy,
						   int wheel, unsigned buttons) {
	if (xSemaphoreTake(lock, 0) != pdTRUE) {
		return false;
	}
	const uint8_t held = mouse_buttons[source];
	mouse_buttons[source] = (uint8_t)buttons;
	const bool taken = move(dx, dy, wheel, all_buttons());
	if (!taken) {
		mouse_buttons[source] = held;
	}
	xSemaphoreGive(lock);
	return taken;
}
