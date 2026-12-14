#pragma once

#include <stdbool.h>

enum { LED_TICK_MS = 100 };

typedef struct {
	bool dark;
	unsigned accesses;
} LedMemory;

static inline bool led_tick(LedMemory* memory, bool running, bool accessed) {
	memory->accesses += running && accessed;
	memory->dark = running && accessed && !memory->dark;
	return running && !memory->dark;
}
