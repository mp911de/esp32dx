#ifndef GUEST_TIMER_H
#define GUEST_TIMER_H

#include <stdbool.h>
#include <stdint.h>
#ifdef ESP_PLATFORM
#include "esp_cpu.h"
#endif

typedef struct GuestTimer GuestTimer;

typedef struct {
	GuestTimer* head;
	GuestTimer* running;
	const long* counter;
	uint32_t start;
	uint32_t limit;
	uint32_t ticks_per_ms;
	uint32_t held_from;
	uint32_t held_ticks;
	uint64_t now;
	uint64_t (*sample)(void*);
	void (*changed)(void*);
	void* opaque;
} GuestClock;

struct GuestTimer {
	GuestClock* clock;
	void (*callback)(void*);
	void* opaque;
	uint64_t due;
	GuestTimer* next;
};

void timer_init(GuestTimer* timer, GuestClock* clock, void (*callback)(void*),
				void* opaque);
void timer_mod(GuestTimer* timer, uint64_t due_ns);
void timer_del(GuestTimer* timer);
void timer_dispatch(GuestClock* clock);
uint64_t clock_now(const GuestClock* clock);

static inline uint32_t clock_ticks(const GuestClock* clock) {
#ifdef ESP_PLATFORM
	(void)clock;
	return (uint32_t)esp_cpu_get_cycle_count();
#else
	return (uint32_t)*clock->counter;
#endif
}

static inline void clock_hold(GuestClock* clock, uint32_t ns) {
	clock->held_ticks = 0;
	if (clock->ticks_per_ms) {
		clock->held_from = clock_ticks(clock);
		clock->held_ticks =
			(uint32_t)((uint64_t)ns * clock->ticks_per_ms / 1000000);
	}
}

static inline bool clock_held(const GuestClock* clock) {
	return clock->held_ticks &&
		   clock_ticks(clock) - clock->held_from < clock->held_ticks;
}

#endif
