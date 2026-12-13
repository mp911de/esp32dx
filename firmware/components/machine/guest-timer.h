#ifndef GUEST_TIMER_H
#define GUEST_TIMER_H

#include <stdint.h>

typedef struct GuestTimer GuestTimer;

typedef struct {
	GuestTimer* head;
	GuestTimer* running;
	const long* counter;
	uint32_t start;
	uint32_t limit;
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

#endif
