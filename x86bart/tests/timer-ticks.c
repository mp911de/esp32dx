#include <stdio.h>
#include <stdlib.h>

#include "i8254.h"
#include "i8259.h"

enum { COUNT = 8522, STEP_NS = 200, QUIET_STEPS = 40, HANDLER_STEPS = 400000 / STEP_NS, LEVELS = 4, DEEPEST = 8 };
#define RUN_NS 6000000000ULL
#define STALL_EVERY_NS 1001300000ULL

static uint64_t real_ns;
static bool requested;

void bart_count_irq(int irq, unsigned serviced) {
	(void)irq;
	(void)serviced;
}

static uint64_t real_time(void* opaque) {
	(void)opaque;
	return real_ns;
}

static void pic_request_interrupt(void* opaque, PicState2* pic) {
	(void)opaque;
	(void)pic;
	requested = true;
}

static void pic_set_line(void* pic, int irq, int level) { i8259_set_irq(pic, irq, level); }

static bool stalled_guest(uint64_t stall_ns) {
	long counter = 0;
	GuestClock clock = {.counter = &counter, .sample = real_time};
	real_ns = 0;
	requested = false;
	PicState2* pic = i8259_init(pic_request_interrupt, NULL);
	i8259_ioport_write(pic, 0x20, 0x11);
	i8259_ioport_write(pic, 0x21, 8);
	i8259_ioport_write(pic, 0x21, 4);
	i8259_ioport_write(pic, 0x21, 1);
	i8259_ioport_write(pic, 0x21, 0xfe);
	i8259_ioport_write(pic, 0x20, 0x0b);
	PITState* pit = i8254_init(0, pic, pic_set_line, &clock);
	i8254_ioport_write(pit, 0x43, 0x36);
	i8254_ioport_write(pit, 0x40, COUNT & 255);
	i8254_ioport_write(pit, 0x40, COUNT >> 8);

	int ran[DEEPEST + 1] = {0}, level = 0, deepest = 0;
	uint64_t ticks = 0, last = 0, stall_at = STALL_EVERY_NS;
	while (real_ns < RUN_NS || level) {
		if (clock.head && clock.head->due <= real_ns) {
			timer_dispatch(&clock);
		}
		if (requested && (!level || ran[level] >= QUIET_STEPS) && level < DEEPEST) {
			requested = false;
			ticks += i8259_read_irq(pic) == 8;
			last = real_ns;
			ran[++level] = 0;
			deepest = level > deepest ? level : deepest;
		}
		if (level && ++ran[level] == QUIET_STEPS && level < LEVELS) {
			i8259_ioport_write(pic, 0x20, 0x20);
		}
		if (level && ran[level] == HANDLER_STEPS) {
			level--;
		}
		counter++;
		real_ns += STEP_NS;
		if (!level && real_ns >= stall_at && real_ns < RUN_NS - STALL_EVERY_NS / 2) {
			real_ns += stall_ns;
			stall_at += STALL_EVERY_NS;
		}
	}
	const uint64_t due = real_ns * PIT_FREQ / COUNT / 1000000000, period = COUNT * 1000000000ULL / PIT_FREQ;
	const uint32_t service = i8259_ioport_read(pic, 0x20);
	const bool good = deepest < LEVELS && !service && real_ns - last <= period + STEP_NS && ticks + 1 >= due && ticks <= due + 1;
	printf("stalls of %llu ms: %s, deepest level %d, in service %02x, %llu of %llu ticks, last %llu ms before the end\n",
		   (unsigned long long)(stall_ns / 1000000), good ? "ok" : "wrong", deepest, service, (unsigned long long)ticks,
		   (unsigned long long)due, (unsigned long long)((real_ns - last) / 1000000));
	free(pit);
	free(pic);
	return good;
}

int main(void) {
	bool good = stalled_guest(0);
	good &= stalled_guest(21000000);
	good &= stalled_guest(40000000);
	good &= stalled_guest(200000000);
	return !good;
}
