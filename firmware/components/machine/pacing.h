#pragma once

#include <stdint.h>

enum { MACHINE_IDLE_BUDGET_US = 10000 };

typedef struct {
	uint64_t last_yield_us;
} MachinePacing;

static inline uint64_t machine_pacing_wait(MachinePacing* pacing,
										   uint64_t now_us, uint64_t due_us,
										   uint64_t tick_us) {
	uint64_t ticks = due_us > now_us ? (due_us - now_us) / tick_us : 0;
	if (ticks == 0 &&
		now_us - pacing->last_yield_us >= MACHINE_IDLE_BUDGET_US) {
		ticks = 1;
	}
	if (ticks != 0) {
		pacing->last_yield_us = now_us;
	}
	return ticks;
}
