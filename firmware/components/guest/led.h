#pragma once

#include <stdbool.h>

enum { LED_TICK_MS = 100 };

typedef struct {
	bool lit;
	unsigned accesses;
} LedMemory;

static inline bool led_tick(LedMemory* memory, bool running, bool accessed) {
	const bool active = running && accessed;
	memory->accesses += active;
	memory->lit = active && !memory->lit;
	return memory->lit;
}
