#include <assert.h>
#include <stdio.h>

#include "guest-timer.h"
static GuestClock clock1;
static GuestTimer a, b, c;
static unsigned visits;
static const uint64_t base = 1ULL << 46;
static void check(void* arg) {
	GuestTimer* order[] = {&a, &b, &a, &c};
	assert(visits < 4 && arg == order[visits]);
	assert(clock_now(&clock1) == base + (visits == 3   ? 5
										 : visits == 2 ? 3
													   : 2));
	if (++visits == 1) {
		timer_mod(&a, base + 2);
		timer_mod(&c, base + 5);
		timer_dispatch(&clock1);
	}
}
static void again(void* arg) {
	GuestTimer* timer = arg;
	visits++;
	assert(visits <= 3);
	timer_mod(timer, visits == 1 ? clock_now(&clock1) : 0);
}
int main(void) {
	timer_init(&a, &clock1, check, &a);
	timer_init(&b, &clock1, check, &b);
	timer_init(&c, &clock1, check, &c);
	timer_mod(&b, base + 7);
	timer_mod(&a, base + 2);
	timer_mod(&b, base + 2);
	timer_mod(&c, base + 1);
	timer_del(&c);
	clock1.now = base + 1;
	timer_dispatch(&clock1);
	assert(!visits);
	clock1.now = base + 6;
	timer_dispatch(&clock1);
	assert(visits == 4 && !clock1.head && clock_now(&clock1) == base + 6);
	visits = 0;
	timer_init(&a, &clock1, again, &a);
	timer_mod(&a, clock1.now);
	timer_dispatch(&clock1);
	assert(visits == 1 && a.due == clock1.now + 1);
	clock1.now++;
	timer_dispatch(&clock1);
	assert(visits == 2 && a.due == clock1.now + 1);
	timer_del(&a);
	clock1.now = UINT64_MAX;
	timer_mod(&a, clock1.now);
	timer_dispatch(&clock1);
	assert(visits == 3 && !clock1.head);
	puts(
		"PASS 64-bit time, rearm, tie order, nested dispatch, cancellation, "
		"restore");
}
