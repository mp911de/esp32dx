#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "machine-core.h"
#include "pc.c"

static uint32_t seed = 0x386;

static uint32_t next(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static void interrupt(void* opaque, int irq, int level) {
	(void)irq;
	if (level) {
		(*(unsigned long*)opaque)++;
	}
}

static unsigned dma_count(PC* pc) {
	unsigned low = pc_io_read(pc, 3);
	return low | (pc_io_read(pc, 3) << 8);
}

static void advance(GuestClock* clock, unsigned us) {
	clock->now += (uint64_t)us * 1000;
	timer_dispatch(clock);
}

static int playback(PC* pc, int reload) {
	const unsigned count = 10416;
	const uint8_t commands[] = {0x41,        0x1f,       0x40, 0x14,
								count & 255, count >> 8, 0x40, 160};
	pc_io_write(pc, 11, reload ? 0x59 : 0x49);
	pc_io_write(pc, 3, count & 255);
	pc_io_write(pc, 3, count >> 8);
	pc_io_write(pc, 10, 1);
	for (size_t i = 0; i < sizeof(commands); i++) {
		pc_io_write(pc, 0x22c, commands[i]);
	}
	pc_io_write(pc, 10, 5);
	advance(pc->clock, 1000000);
	int16_t masked[256] = {0};
	sb16_audio_callback(pc->sb16, (uint8_t*)masked, sizeof(masked));
	pc_io_write(pc, 10, 1);
	if (dma_count(pc) != count) {
		return 0;
	}
	for (int i = 0; i < 101; i++) {
		if (i == 100 && (pc_io_read(pc, 8) & 2)) {
			return 0;
		}
		advance(pc->clock, 10000);
		int16_t audio[441 * 2] = {0};
		sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	}
	return (pc_io_read(pc, 8) & 2) && !(pc_io_read(pc, 8) & 2) &&
		   (pc_io_read(pc, 9) & 2) == (reload ? 0 : 2) &&
		   dma_count(pc) == (reload ? count : 0xffff);
}

static int e2_reload(PC* pc, const char* ram) {
	pc_io_write(pc, 0x226, 1);
	pc_io_write(pc, 0x226, 0);
	pc_io_read(pc, 0x22a);
	pc_io_write(pc, 0xb, 0x55);
	pc_io_write(pc, 0x83, 1);
	pc_io_write(pc, 2, 0);
	pc_io_write(pc, 2, 0);
	pc_io_write(pc, 3, 0);
	pc_io_write(pc, 3, 0);
	pc_io_write(pc, 0xa, 1);
	pc_io_write(pc, 0x22c, 0xe2);
	pc_io_write(pc, 0x22c, 6);
	if (ram[0x10000] != 0x3a || !(pc_io_read(pc, 8) & 2)) {
		return 0;
	}
	pc_io_write(pc, 0x22c, 0xe2);
	pc_io_write(pc, 0x22c, 0x6b);
	return ram[0x10000] == 8 && (pc_io_read(pc, 8) & 2) && dma_count(pc) == 0;
}

static int single_cycle(PC* pc, uint8_t command, int decrement) {
	int wide = command == 0xb0;
	int addr = wide ? 0xc4 : 2;
	int count = wide ? 0xc6 : 3;
	pc_io_write(pc, wide ? 0xd6 : 0xb, decrement ? 0x69 : 0x49);
	pc_io_write(pc, wide ? 0x8b : 0x83, wide ? 2 : 1);
	pc_io_write(pc, addr, decrement ? 1 : 0xfe);
	pc_io_write(pc, addr, decrement ? 0 : 0xff);
	pc_io_write(pc, count, 3);
	pc_io_write(pc, count, 0);
	pc_io_write(pc, wide ? 0xd4 : 0xa, 1);
	pc_io_write(pc, 0x224, 0x82);
	pc_io_write(pc, 0x22c, 0x41);
	pc_io_write(pc, 0x22c, 0xac);
	pc_io_write(pc, 0x22c, 0x44);
	pc_io_write(pc, 0x22c, command);
	if (command != 0x14) {
		pc_io_write(pc, 0x22c, 0x30);
	}
	pc_io_write(pc, 0x22c, 3);
	pc_io_write(pc, 0x22c, 0);
	int16_t audio[441 * 2] = {0};
	advance(pc->clock, 100);
	int pending = pc_io_read(pc, 0x225) & 3;
	pc_io_read16(pc, 0x22e);
	advance(pc->clock, 9900);
	sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	const int16_t mono[441 * 2] = {0,      0,      -256,  -256,
								   -16384, -16384, 16384, 16384};
	const int16_t forward[441 * 2] = {-32768, 32512, 16384, -16384};
	const int16_t reverse[441 * 2] = {-16384, 16384, 32512, -32768};
	return (pc_io_read(pc, wide ? 0xd0 : 8) & 2) && pending == (wide ? 2 : 1) &&
		   (command == 0x14 ? !memcmp(audio, mono, sizeof(mono))
							: !memcmp(audio, decrement ? reverse : forward,
									  sizeof(forward)));
}

enum {
	SAMPLES = 513,
	START_US = 1300,
	MASK_US = 5000,
	RESUME_US = 8000,
	HALT_US = 9500,
	CONTINUE_US = 12500,
	CHANGE_US = 13000
};

static int expected(int64_t frame, int rate, int bits, bool reload, bool mask,
					int new_rate) {
	const int64_t time = (frame + 1) * 1000000 - START_US * 44100LL;
	if (time < 0) {
		return 0;
	}
	int sample = time * rate / 44100000000LL;
	if (new_rate && sample > HALT_US * rate / 1000000) {
		if (time < CONTINUE_US * 44100LL) {
			return 0;
		}
		int after = (time - CONTINUE_US * 44100LL) * rate / 44100000000LL;
		if (time >= CHANGE_US * 44100LL) {
			after = (CHANGE_US - CONTINUE_US) * rate / 1000000 +
					(time - CHANGE_US * 44100LL) * new_rate / 44100000000LL;
		}
		if (!after) {
			return 0;
		}
		sample = HALT_US * rate / 1000000 + after;
	}
	if (mask && sample > MASK_US * rate / 1000000) {
		if (sample <= RESUME_US * rate / 1000000) {
			return 0;
		}
		sample -= RESUME_US * rate / 1000000 - MASK_US * rate / 1000000;
	}
	if (!sample || (!reload && sample > SAMPLES)) {
		return 0;
	}
	int ramp = (sample - 1) % SAMPLES % 128;
	return -32768 + ramp * (bits == 8 ? 256 : 257);
}

static int probe(int bits, int rate, int block, bool reload, bool mask,
				 int new_rate, bool late) {
	char ram[SAMPLES * 2];
	bool wide = bits == 16;
	for (int i = 0; i < SAMPLES; i++) {
		if (wide) {
			ram[i * 2] = i % 128;
			ram[i * 2 + 1] = i % 128 - 128;
		} else {
			ram[i] = i % 128;
		}
	}
	const long cycle = 0;
	const uint64_t origin = 1234567890123ULL;
	GuestClock clock = {.counter = &cycle, .now = origin};
	PC pc = {.clock = &clock,
			 .isa_dma = i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
			 .isa_hdma = i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1)};
	unsigned long interrupts = 0;
	pc.sb16 = sb16_new(0x220, 5, pc.isa_dma, pc.isa_hdma, &interrupts,
					   interrupt, &clock);
	sb16_audio_boot(pc.sb16, origin);
	clock.now = origin + START_US * 1000;
	int count = wide ? 0xc6 : 3;
	int mask_port = wide ? 0xd4 : 0xa;
	pc_io_write(&pc, wide ? 0xd6 : 0xb, reload ? 0x59 : 0x49);
	pc_io_write(&pc, count, (SAMPLES - 1) & 255);
	pc_io_write(&pc, count, (SAMPLES - 1) >> 8);
	pc_io_write(&pc, mask_port, 1);
	pc_io_write(&pc, 0x22c, 0x41);
	pc_io_write(&pc, 0x22c, rate >> 8);
	pc_io_write(&pc, 0x22c, rate & 255);
	pc_io_write(&pc, 0x22c, (wide ? 0xb0 : 0xc0) | (reload ? 6 : 0));
	pc_io_write(&pc, 0x22c, wide ? 0x10 : 0);
	pc_io_write(&pc, 0x22c, (SAMPLES - 1) & 255);
	pc_io_write(&pc, 0x22c, (SAMPLES - 1) >> 8);

	int frames = 0, errors = 0, gaps = 0;
	bool in_gap = false;
	for (int us = 0; us <= 150000; us += 500) {
		clock.now = origin + (START_US + us) * 1000;
		if (late) {
			sb16_dma_sync(pc.sb16);
		}
		timer_dispatch(&clock);
		sb16_dma_sync(pc.sb16);
		if (mask && (us == MASK_US || us == RESUME_US)) {
			pc_io_write(&pc, mask_port, us == MASK_US ? 5 : 1);
		}
		if (new_rate && (us == HALT_US || us == CONTINUE_US)) {
			pc_io_write(&pc, 0x22c, us == HALT_US ? 0xd0 : 0xd4);
		}
		if (new_rate && us == CHANGE_US) {
			pc_io_write(&pc, 0x22c, 0x41);
			pc_io_write(&pc, 0x22c, new_rate >> 8);
			pc_io_write(&pc, 0x22c, new_rate & 255);
		}
		while ((clock.now - origin) * 44100 / 1000000000 >=
			   (uint64_t)(frames + block)) {
			int16_t audio[512 * 2] = {0};
			sb16_audio_callback(pc.sb16, (uint8_t*)audio, block * 4);
			for (int i = 0; i < block; i++, frames++) {
				int want = expected(frames, rate, bits, reload, mask, new_rate);
				int left = audio[i * 2], right = audio[i * 2 + 1];
				bool gap = want && !left && !right;
				gaps += gap && !in_gap;
				in_gap = gap;
				if (left != want || right != want) {
					if (!errors) {
						printf("first frame=%d expected=%d got=%d,%d ", frames,
							   want, left, right);
					}
					errors++;
				}
			}
		}
	}
	printf(
		"%d-bit %d Hz block=%d %s mask=%d new_rate=%d late=%d frames=%d "
		"gaps=%d "
		"mismatches=%d\n",
		bits, rate, block, reload ? "auto" : "single", mask, new_rate, late,
		frames, gaps, errors);
	free(pc.sb16);
	free(pc.isa_dma);
	free(pc.isa_hdma);
	return errors != 0;
}

static int waveforms(void) {
	const int rates[] = {8000, 11025, 22050, 44100};
	const int blocks[] = {64, 127, 128, 512};
	int failures = 0;
	for (int bits = 8; bits <= 16; bits += 8) {
		for (size_t r = 0; r < sizeof(rates) / sizeof(*rates); r++) {
			for (size_t b = 0; b < sizeof(blocks) / sizeof(*blocks); b++) {
				for (int mode = 0; mode < 16; mode++) {
					failures +=
						probe(bits, rates[r], blocks[b], mode & 1, mode & 2,
							  mode & 4 ? (rates[r] == 44100 ? 8000 : 44100) : 0,
							  mode & 8);
				}
			}
		}
	}
	return failures != 0;
}

int main(int argc, char** argv) {
	if (waveforms()) {
		return 1;
	}
	static char ram[1 << 20];
	unsigned long interrupts = 0;
	I8257State* dma[] = {i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
						 i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1)};
	const long cycle = 0;
	GuestClock clock = {.counter = &cycle};
	SB16State* card =
		sb16_new(0x220, 5, dma[0], dma[1], &interrupts, interrupt, &clock);
	sb16_audio_boot(card, clock.now);
	PC pc = {.clock = &clock,
			 .sb16 = card,
			 .isa_dma = dma[0],
			 .isa_hdma = dma[1],
			 .adlib = adlib_new(&clock)};
	const uint8_t auto_init[] = {0x48, 1, 0, 0x1c};
	for (size_t i = 0; i < sizeof(auto_init); i++) {
		pc_io_write(&pc, 0x22c, auto_init[i]);
	}
	pc_io_write(&pc, 0x226, 1);
	pc_io_write(&pc, 0x226, 0);
	if (interrupts || pc_io_read(&pc, 0x22a) != 0xaa) {
		fputs("Auto-init reset failed\n", stderr);
		return 1;
	}
	ram[0x1fffe] = ram[0x3fffd] = -128;
	ram[0x1ffff] = ram[0x3ffff] = 127;
	ram[0x10000] = ram[0x20001] = 64;
	ram[0x10001] = ram[0x20003] = -64;
	const uint8_t commands[] = {0xc0, 0xb0, 0x14};
	for (size_t i = 0; i < sizeof(commands); i++) {
		if (!single_cycle(&pc, commands[i], 0) ||
			(commands[i] != 0x14 && !single_cycle(&pc, commands[i], 1))) {
			fprintf(stderr, "Single-cycle IRQ or PCM failed for %02x\n",
					commands[i]);
			return 1;
		}
	}
	const struct {
		uint8_t command;
		uint16_t count;
		unsigned delay;
	} timers[] = {{0xf2, 0, 10}, {0x80, 0, 125}, {0x80, 319, 40000}};
	pc_io_write(&pc, 0x224, 0x82);
	pc_io_write(&pc, 0x22c, 0x41);
	pc_io_write(&pc, 0x22c, 0x1f);
	pc_io_write(&pc, 0x22c, 0x40);
	for (size_t i = 0; i < sizeof(timers) / sizeof(*timers); i++) {
		interrupts = 0;
		pc_io_write(&pc, 0x22c, timers[i].command);
		if (timers[i].command == 0x80) {
			pc_io_write(&pc, 0x22c, timers[i].count & 255);
			pc_io_write(&pc, 0x22c, timers[i].count >> 8);
		}
		clock.now += (timers[i].delay - 1) * 1000;
		if ((pc_io_read(&pc, 0x225) & 1) || interrupts) {
			fprintf(stderr, "Early %02x interrupt\n", timers[i].command);
			return 1;
		}
		clock.now += 1000;
		if (!(pc_io_read(&pc, 0x225) & 1) || interrupts != 1) {
			fprintf(stderr, "Missing %02x interrupt\n", timers[i].command);
			return 1;
		}
		pc_io_read(&pc, 0x22e);
		if ((pc_io_read(&pc, 0x225) & 1) || interrupts != 1) {
			fputs("IRQ acknowledgement failed\n", stderr);
			return 1;
		}
	}
	if (!e2_reload(&pc, ram)) {
		fputs("E2 DMA reload failed\n", stderr);
		return 1;
	}
	if (!playback(&pc, 0) || !playback(&pc, 1)) {
		fputs("Rate change or DMA terminal count failed\n", stderr);
		return 1;
	}
	interrupts = 0;
	unsigned seconds = argc > 1 ? atoi(argv[1]) : 0;
	struct timespec start, now;
	clock_gettime(CLOCK_MONOTONIC, &start);
	alarm(seconds + 30);
	unsigned long steps = 0;
	do {
		for (int i = 0; i < 1000000; i++) {
			uint32_t op = next();
			uint8_t value = op >> 24;
			int high = (op >> 4) & 1;
			int reg = ((op >> 5) & 7) << high;
			switch (op & 15) {
				case 0:
					pc_io_write(&pc, 0x226, 1);
					pc_io_write(&pc, 0x226, 0);
					break;
				case 1:
					pc_io_read(&pc, 0x22a);
					break;
				case 2:
					pc_io_read(&pc, 0x22c + (value & 3));
					break;
				case 3:
					pc_io_write(&pc, 0x224, op >> 8);
					pc_io_write(&pc, 0x225, value);
					pc_io_read(&pc, 0x225);
					break;
				case 4:
					pc_io_write(&pc, high ? 0x8b : 0x83, value);
					break;
				case 5:
				case 6:
					pc_io_write(&pc, (high ? 0xc0 : 0) + reg, value);
					break;
				case 7:
				case 8:
					pc_io_write(&pc, (high ? 0xd0 : 8) + reg, value);
					break;
				case 9: {
					advance(&clock, 10);
					int16_t audio[256] = {0};
					sb16_audio_callback(card, (uint8_t*)audio, sizeof(audio));
					break;
				}
				case 10: {
					int port = (high ? 0x388 : 0x220) + (reg & 2);
					pc_io_write(&pc, port, op >> 8);
					pc_io_write(&pc, port + 1, value);
					pc_io_read(&pc, port);
					break;
				}
				case 11:
					pc_io_write(&pc, 0x22a, value);
					pc_io_read16(&pc, 0x22e);
					break;
				default:
					pc_io_write(&pc, 0x22c, value);
			}
		}
		steps += 1000000;
		clock_gettime(CLOCK_MONOTONIC, &now);
	} while (
		steps < 64000000 || now.tv_sec - start.tv_sec < seconds ||
		(now.tv_sec - start.tv_sec == seconds && now.tv_nsec < start.tv_nsec));
	printf("sound stress: %lu steps, %lu interrupts\n", steps, interrupts);
	adlib_free(pc.adlib);
	free(card);
	free(dma[0]);
	free(dma[1]);
	return !interrupts;
}
