#include "guest-timer.h"

#include <stddef.h>

uint64_t clock_now(const GuestClock* clock) {
	return clock->sample ? clock->sample(clock->opaque) : clock->now;
}

void timer_init(GuestTimer* timer, GuestClock* clock, void (*callback)(void*),
				void* opaque) {
	*timer =
		(GuestTimer){.clock = clock, .callback = callback, .opaque = opaque};
}

static void unlink_timer(GuestTimer* timer) {
	GuestTimer** link = &timer->clock->head;
	while (*link && *link != timer) {
		link = &(*link)->next;
	}
	if (*link) {
		*link = timer->next;
		timer->next = NULL;
	}
}

void timer_del(GuestTimer* timer) {
	GuestClock* clock = timer->clock;
	GuestTimer* head = clock->head;
	unlink_timer(timer);
	if (head != clock->head && !clock->running && clock->changed) {
		clock->changed(clock->opaque);
	}
}

void timer_mod(GuestTimer* timer, uint64_t due_ns) {
	GuestClock* clock = timer->clock;
	GuestTimer* head = clock->head;
	unlink_timer(timer);
	if (clock->running == timer && due_ns <= clock->now) {
		if (clock->now == UINT64_MAX) {
			return;
		}
		due_ns = clock->now + 1;
	}
	GuestTimer** link = &clock->head;
	while (*link && (*link)->due <= due_ns) {
		link = &(*link)->next;
	}
	timer->due = due_ns;
	timer->next = *link;
	*link = timer;
	if ((clock->head == timer || head == timer) && !clock->running &&
		clock->changed) {
		clock->changed(clock->opaque);
	}
}

void timer_dispatch(GuestClock* clock) {
	uint64_t now = clock_now(clock);
	GuestTimer* running = clock->running;
	clock->present = now;
	while (clock->head && clock->head->due <= now) {
		GuestTimer* timer = clock->head;
		clock->head = timer->next;
		timer->next = NULL;
		uint64_t (*sample)(void*) = clock->sample;
		clock->sample = NULL;
		clock->running = timer;
		clock->now = timer->due;
		timer->callback(timer->opaque);
		clock->running = running;
		clock->now = now;
		clock->sample = sample;
	}
	if (!running && clock->changed) {
		clock->changed(clock->opaque);
	}
}
