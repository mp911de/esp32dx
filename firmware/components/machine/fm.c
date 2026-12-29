#include "fm.h"

#include <stdatomic.h>
#include <stdbool.h>
#include <string.h>

#include "allocation.h"
#include "fmopl.h"
#include "machine.h"
#include "pcm.h"

enum {
	CHIP_CLOCK = 3579545,
	STATUS_READ_NS = 1000,
	QUEUE = 2048,
	FULL_WAIT_US = 1000,
	FULL_WAITS = 20,
	REGISTER_TIMERS = 0x02,
	REGISTER_CONTROL = 0x04,
	STATUS_ANY = 0x80,
	STATUS_BITS = 0x78,
	STATUS_ALWAYS = 0x06,
	EVENT_OVERFLOW = 0xFD00,
	EVENT_RESET = 0xFE00,
	EVENT_FRAMES = 0xFF00
};

struct AdlibState {
	GuestTimer timers[2];
	uint64_t left_ns[2];
	uint8_t address;
	uint8_t status;
	uint8_t mask;
	uint8_t count[2];
	bool counting[2];
	FM_OPL* chip;
	bool sounding;
	atomic_uint written;
	atomic_uint read;
	uint16_t events[QUEUE];
};

static void queue(AdlibState* fm, unsigned event) {
	const unsigned at =
		atomic_load_explicit(&fm->written, memory_order_relaxed);
	for (int wait = 0;
		 at - atomic_load_explicit(&fm->read, memory_order_acquire) == QUEUE;
		 wait++) {
		if (wait == FULL_WAITS) {
			return;
		}
		machine_clock_wait(machine_clock_us() + FULL_WAIT_US);
	}
	fm->events[at % QUEUE] = (uint16_t)event;
	atomic_store_explicit(&fm->written, at + 1, memory_order_release);
}

static void update_status(AdlibState* fm, unsigned flags) {
	fm->status = (uint8_t)(flags & (STATUS_ANY - 1));
	if (fm->status & fm->mask) {
		fm->status |= STATUS_ANY;
	}
}

static void arm(AdlibState* fm, int timer) {
	const uint64_t period_ns = timer == 0 ? 80000 : 320000;
	fm->left_ns[timer] = (256 - fm->count[timer]) * period_ns;
	timer_mod(&fm->timers[timer],
			  clock_now(fm->timers[timer].clock) + fm->left_ns[timer]);
}

static void overflow(AdlibState* fm, int timer) {
	update_status(fm, fm->status | (timer == 0 ? 0x40U : 0x20U));
	if (timer == 0) {
		queue(fm, EVENT_OVERFLOW);
	}
	arm(fm, timer);
}

static void overflow_first(void* opaque) { overflow(opaque, 0); }

static void overflow_second(void* opaque) { overflow(opaque, 1); }

static void control(AdlibState* fm, uint8_t value) {
	if (value & STATUS_ANY) {
		update_status(fm, 0);
		return;
	}
	fm->mask = (uint8_t)((~value & STATUS_BITS) | 1);
	update_status(fm, fm->status & ~(value & STATUS_BITS));
	for (int timer = 1; timer >= 0; timer--) {
		const bool start = value >> timer & 1;
		if (start == fm->counting[timer]) {
			continue;
		}
		fm->counting[timer] = start;
		if (start) {
			arm(fm, timer);
		} else {
			fm->left_ns[timer] = 0;
			timer_del(&fm->timers[timer]);
		}
	}
}

void adlib_write(void* opaque, uint32_t port, uint32_t value) {
	AdlibState* fm = opaque;
	if (!(port & 1)) {
		fm->address = (uint8_t)value;
	} else if (fm->address == REGISTER_CONTROL) {
		control(fm, (uint8_t)value);
	} else if (fm->address >> 1 == REGISTER_TIMERS >> 1) {
		fm->count[fm->address & 1] = (uint8_t)value;
	} else if (fm->address < EVENT_OVERFLOW >> 8) {
		queue(fm, (unsigned)fm->address << 8 | (value & 0xFF));
	}
}

uint32_t adlib_read(void* opaque, uint32_t port) {
	AdlibState* fm = opaque;
	if (port & 1) {
		return 0;
	}
	for (int timer = 0; timer < 2; timer++) {
		if (fm->left_ns[timer] > STATUS_READ_NS) {
			fm->left_ns[timer] -= STATUS_READ_NS;
		} else if (fm->left_ns[timer]) {
			overflow(fm, timer);
		}
	}
	return (fm->status & (fm->mask | STATUS_ANY)) | STATUS_ALWAYS;
}

void adlib_callback(void* opaque, uint8_t* stream, int free) {
	(void)stream;
	queue(opaque, EVENT_FRAMES | (unsigned)free / sizeof(int16_t));
}

static unsigned apply_until_frames(AdlibState* fm) {
	unsigned at = atomic_load_explicit(&fm->read, memory_order_relaxed);
	unsigned frames = 0;
	while (frames == 0 &&
		   at != atomic_load_explicit(&fm->written, memory_order_acquire)) {
		const unsigned event = fm->events[at++ % QUEUE];
		switch (event & 0xFF00) {
			case EVENT_FRAMES:
				frames = event & 0xFF;
				break;
			case EVENT_RESET:
				OPLReset(fm->chip);
				fm->sounding = false;
				break;
			case EVENT_OVERFLOW:
				(void)OPLTimerOver(fm->chip, 0);
				break;
			default:
				(void)OPLWrite(fm->chip, 0, (int)(event >> 8));
				(void)OPLWrite(fm->chip, 1, (int)(event & 0xFF));
				fm->sounding = true;
		}
		atomic_store_explicit(&fm->read, at, memory_order_release);
	}
	return frames;
}

void fm_render(AdlibState* fm, int16_t* mono, unsigned frames) {
	memset(mono, 0, frames * sizeof(*mono));
	for (unsigned done = 0; done < frames;) {
		const unsigned queued = apply_until_frames(fm);
		if (queued == 0 || queued > frames - done) {
			return;
		}
		if (fm->sounding) {
			YM3812UpdateOne(fm->chip, mono + done, (int)queued);
		}
		done += queued;
	}
}

void adlib_reset(AdlibState* s) {
	s->address = s->status = 0;
	s->mask = STATUS_BITS | 1;
	for (int timer = 0; timer < 2; timer++) {
		s->count[timer] = 0;
		s->counting[timer] = false;
		s->left_ns[timer] = 0;
		timer_del(&s->timers[timer]);
	}
	queue(s, EVENT_RESET);
}

void adlib_free(AdlibState* s) {
	timer_del(&s->timers[0]);
	timer_del(&s->timers[1]);
	OPLDestroy(s->chip);
	machine_free(s);
}

AdlibState* adlib_new(GuestClock* clock) {
	AdlibState* fm = machine_calloc(1, sizeof(*fm));
	fm->chip = OPLCreate(CHIP_CLOCK, PCM_RATE);
	if (fm->chip == NULL) {
		machine_free(fm);
		return NULL;
	}
	fm->mask = STATUS_BITS | 1;
	timer_init(&fm->timers[0], clock, overflow_first, fm);
	timer_init(&fm->timers[1], clock, overflow_second, fm);
	return fm;
}
