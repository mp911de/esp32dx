#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>

#include "machine-core.h"
#include "pc.c"

static uint32_t seed = 0x386;

static const struct {
	const char* name;
	SoundCard sound;
	int version;
	int rates[4];
} cards[] = {{"sb16", SOUND_SB16, 0x0405, {8000, 11025, 22050, 44100}},
			 {"sbpro", SOUND_SBPRO, 0x0302, {8000, 10000, 12500, 20000}}};

static int line;

static uint32_t next(void) {
	seed ^= seed << 13;
	seed ^= seed >> 17;
	seed ^= seed << 5;
	return seed;
}

static void interrupt(void* opaque, int irq, int level) {
	(void)irq;
	line = level;
	if (level) {
		(*(unsigned long*)opaque)++;
	}
}

static int pending(PC* pc) {
	int status = pc_io_read(pc, 0x225) & 3;
	return pc->sound == SOUND_SBPRO ? line : status;
}

static void dsp(PC* pc, const uint8_t* commands, size_t count) {
	for (size_t i = 0; i < count; i++) {
		pc_io_write(pc, 0x22c, commands[i]);
	}
}

static void put(PC* pc, int reg, int value) {
	pc_io_write(pc, 0x224, reg);
	pc_io_write(pc, 0x225, value);
}

static void set_rate(PC* pc, int rate) {
	const uint8_t exact[] = {0x41, rate >> 8, rate & 255};
	const uint8_t constant[] = {
		0x40, 256 - 1000000 / rate, 0x41, 0xac, 0x44, 0xd5, 0xd9};
	if (pc->sound == SOUND_SBPRO) {
		dsp(pc, constant, sizeof(constant));
	} else {
		dsp(pc, exact, sizeof(exact));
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
	const uint8_t commands[] = {0x14, count & 255, count >> 8, 0x40, 160};
	pc_io_write(pc, 11, reload ? 0x59 : 0x49);
	pc_io_write(pc, 3, count & 255);
	pc_io_write(pc, 3, count >> 8);
	pc_io_write(pc, 10, 1);
	set_rate(pc, 8000);
	dsp(pc, commands, sizeof(commands));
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
	set_rate(pc, 44100);
	pc_io_write(pc, 0x22c, command);
	if (command != 0x14) {
		pc_io_write(pc, 0x22c, 0x30);
	}
	pc_io_write(pc, 0x22c, 3);
	pc_io_write(pc, 0x22c, 0);
	int16_t audio[441 * 2] = {0};
	advance(pc->clock, 100);
	int raised = pending(pc);
	pc_io_read16(pc, 0x22e);
	advance(pc->clock, 9900);
	sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	const int16_t mono[441 * 2] = {0,      0,      -256,  -256,
								   -16384, -16384, 16384, 16384};
	const int16_t forward[441 * 2] = {-32768, 32512, 16384, -16384};
	const int16_t reverse[441 * 2] = {-16384, 16384, 32512, -32768};
	return (pc_io_read(pc, wide ? 0xd0 : 8) & 2) && raised == (wide ? 2 : 1) &&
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

static int probe(size_t card, int bits, int rate, int block, bool reload,
				 bool mask, int new_rate, bool late) {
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
			 .sound = cards[card].sound,
			 .isa_dma = i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
			 .isa_hdma = i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1)};
	unsigned long interrupts = 0;
	pc.sb16 = sb16_new(0x220, 5, cards[card].version, pc.isa_dma, pc.isa_hdma,
					   &interrupts, interrupt, &clock);
	sb16_audio_boot(pc.sb16, origin);
	put(&pc, 0x22, 0);
	put(&pc, 0x04, 0);
	put(&pc, 0x22, 0xff);
	put(&pc, 0x04, 0xff);
	clock.now = origin + START_US * 1000;
	int count = wide ? 0xc6 : 3;
	int mask_port = wide ? 0xd4 : 0xa;
	pc_io_write(&pc, wide ? 0xd6 : 0xb, reload ? 0x59 : 0x49);
	pc_io_write(&pc, count, (SAMPLES - 1) & 255);
	pc_io_write(&pc, count, (SAMPLES - 1) >> 8);
	pc_io_write(&pc, mask_port, 1);
	set_rate(&pc, rate);
	const uint8_t low = (SAMPLES - 1) & 255, high = (SAMPLES - 1) >> 8;
	const uint8_t play[] = {(wide ? 0xb0 : 0xc0) | (reload ? 6 : 0),
							wide ? 0x10 : 0, low, high};
	const uint8_t once[] = {0xd1, 0x14, low, high};
	const uint8_t again[] = {0xd1, 0x48, low, high, 0x1c};
	if (pc.sound == SOUND_SB16) {
		dsp(&pc, play, sizeof(play));
	} else if (reload) {
		dsp(&pc, again, sizeof(again));
	} else {
		dsp(&pc, once, sizeof(once));
	}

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
			set_rate(&pc, new_rate);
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
		"%s %d-bit %d Hz block=%d %s mask=%d new_rate=%d late=%d frames=%d "
		"gaps=%d "
		"mismatches=%d\n",
		cards[card].name, bits, rate, block, reload ? "auto" : "single", mask,
		new_rate, late, frames, gaps, errors);
	free(pc.sb16);
	free(pc.isa_dma);
	free(pc.isa_hdma);
	return errors != 0;
}

static int waveforms(size_t card) {
	const int* rates = cards[card].rates;
	const int blocks[] = {64, 127, 128, 512};
	int failures = 0;
	const int widest = cards[card].sound == SOUND_SB16 ? 16 : 8;
	for (int bits = 8; bits <= widest; bits += 8) {
		for (size_t r = 0; r < 4; r++) {
			for (size_t b = 0; b < sizeof(blocks) / sizeof(*blocks); b++) {
				for (int mode = 0; mode < 16; mode++) {
					failures += probe(
						card, bits, rates[r], blocks[b], mode & 1, mode & 2,
						mode & 4 ? (r == 3 ? rates[0] : rates[3]) : 0,
						mode & 8);
				}
			}
		}
	}
	return failures != 0;
}

static void transfer(PC* pc, unsigned count, uint8_t mode) {
	pc_io_write(pc, 0xa, 5);
	pc_io_write(pc, 0xc, 0);
	pc_io_write(pc, 2, 0);
	pc_io_write(pc, 2, 0);
	pc_io_write(pc, 0x83, 0);
	pc_io_write(pc, 3, (count - 1) & 255);
	pc_io_write(pc, 3, (count - 1) >> 8);
	pc_io_write(pc, 0xb, mode);
	pc_io_write(pc, 0xa, 1);
}

static int listen(PC* pc, int* audible) {
	int16_t audio[512 * 2] = {0};
	int wrong = 0;
	sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	for (int i = 0; i < 512; i++) {
		int left = audio[2 * i], right = audio[2 * i + 1];
		*audible += left < 0 && right > 0;
		wrong += (left || right) && !(left < 0 && right > 0);
	}
	return wrong;
}

static int block(PC* pc, unsigned long* interrupts, int bytes, int change) {
	const uint8_t play[] = {0x40, 240, 0x14, (bytes - 1) & 255,
							(bytes - 1) >> 8};
	const uint8_t slower[] = {0x40, 236};
	const int frames = (bytes + 1) / 2;
	int us = 32 * frames, audible = 0;
	*interrupts = 0;
	transfer(pc, bytes, 0x49);
	dsp(pc, play, sizeof(play));
	if (change) {
		us = 32 * change + 40 * (frames - change);
		advance(pc->clock, 32 * change);
		dsp(pc, slower, sizeof(slower));
		advance(pc->clock, 40 * (frames - change) - 1);
	} else {
		advance(pc->clock, us - 1);
	}
	const unsigned long early = *interrupts;
	advance(pc->clock, 1);
	const unsigned long raised = *interrupts;
	advance(pc->clock, 1000);
	const int wrong = listen(pc, &audible);
	const int heard = (us - (bytes & 1) * (change ? 40 : 32)) * 441 / 10000;
	pc_io_read(pc, 0x22e);
	if (early || raised != 1 || *interrupts != 1 || wrong ||
		abs(audible - heard) > 1 || dma_count(pc) != 0xffff) {
		fprintf(stderr,
				"Stereo block of %d bytes: change=%d early=%lu raised=%lu "
				"wrong=%d audible=%d expected=%d\n",
				bytes, change, early, raised, wrong, audible, heard);
		return 1;
	}
	return 0;
}

static int loops(PC* pc, unsigned long* interrupts, int bytes, int buffer) {
	const uint8_t play[] = {0x40, 240, 0x48, bytes - 1, 0, 0x1c};
	const uint8_t halt[] = {0xd0, 0xda};
	int wrong = 0, audible = 0;
	*interrupts = 0;
	transfer(pc, buffer, 0x59);
	dsp(pc, play, sizeof(play));
	for (int us = 0; us < 96000; us += 8) {
		advance(pc->clock, 8);
		if (us % 8000 == 0) {
			wrong += listen(pc, &audible);
		}
	}
	dsp(pc, halt, sizeof(halt));
	wrong += listen(pc, &audible);
	pc_io_read(pc, 0x22e);
	if (*interrupts != 6000UL / bytes ||
		(buffer % 2 == 0 && (wrong || audible < 4200))) {
		fprintf(stderr,
				"Stereo loop of %d bytes in %d: interrupts=%lu wrong=%d "
				"audible=%d\n",
				bytes, buffer, *interrupts, wrong, audible);
		return 1;
	}
	return 0;
}

static int stereo(void) {
	const int lengths[] = {1, 2, 3, 127, 128, 129, 255, 257, 513};
	char* ram = malloc(513);
	for (int i = 0; i < 513; i++) {
		ram[i] = i & 1 ? 0xc0 + i % 32 : 0x20 + i % 32;
	}
	const long cycle = 0;
	GuestClock clock = {.counter = &cycle};
	PC pc = {.clock = &clock,
			 .sound = SOUND_SBPRO,
			 .isa_dma = i8257_new(ram, 513, 0, 0x80, 0x480, 0),
			 .isa_hdma = i8257_new(ram, 513, 0xc0, 0x88, 0x488, 1)};
	unsigned long interrupts = 0;
	pc.sb16 = sb16_new(0x220, 5, 0x0302, pc.isa_dma, pc.isa_hdma, &interrupts,
					   interrupt, &clock);
	sb16_audio_boot(pc.sb16, clock.now);
	pc_io_write(&pc, 0x224, 0x0e);
	pc_io_write(&pc, 0x225, 2);
	pc_io_write(&pc, 0x22c, 0xd1);
	int failures = 0;
	for (size_t i = 0; i < sizeof(lengths) / sizeof(*lengths); i++) {
		failures += block(&pc, &interrupts, lengths[i], 0);
		failures += lengths[i] > 20 && block(&pc, &interrupts, lengths[i], 10);
	}
	for (int bytes = 2; bytes < 6; bytes++) {
		failures += loops(&pc, &interrupts, bytes, 256);
		failures += loops(&pc, &interrupts, bytes, 257);
	}
	failures += block(&pc, &interrupts, 2, 0);
	printf("sbpro stereo: %zu lengths, %d failures\n",
		   sizeof(lengths) / sizeof(*lengths), failures);
	free(pc.sb16);
	free(pc.isa_dma);
	free(pc.isa_hdma);
	free(ram);
	return failures != 0;
}

static int replies(PC* pc, int command, int first, int second) {
	if (command) {
		pc_io_write(pc, 0x22c, command);
	}
	int right =
		pc_io_read(pc, 0x22e) == 0xff && (int)pc_io_read(pc, 0x22a) == first;
	if (second >= 0) {
		right &= pc_io_read(pc, 0x22e) == 0xff &&
				 (int)pc_io_read(pc, 0x22a) == second;
	}
	return right && pc_io_read(pc, 0x22e) == 0x7f;
}

static int reset_card(PC* pc) {
	pc_io_write(pc, 0x226, 1);
	pc_io_write(pc, 0x226, 0);
	return replies(pc, 0, 0xaa, -1) && pc_io_read(pc, 0x22c) == 0;
}

static int busy(PC* pc) {
	const uint8_t dropped[] = {0xe1, 0xd1, 0xd3, 0xd0, 0xda, 0xb0, 0x40, 0x14};
	dsp(pc, dropped, sizeof(dropped));
	return pc_io_read(pc, 0x22c) == 0x80;
}

static int heard(PC* pc) {
	int16_t audio[512 * 2] = {0};
	int audible = 0;
	sb16_dma_sync(pc->sb16);
	sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	for (int i = 0; i < 512; i++) {
		if (audio[2 * i] != audio[2 * i + 1] ||
			(audio[2 * i] && audio[2 * i] != 0x4000)) {
			return -1;
		}
		audible += audio[2 * i] != 0;
	}
	return audible;
}

static int fast_block(PC* pc, unsigned long* interrupts, int bytes, int on) {
	const uint8_t play[] = {on ? 0xd1 : 0xd3, 0x40, 240, 0x48,
							bytes - 1,        0,    0x91};
	*interrupts = 0;
	transfer(pc, bytes, 0x49);
	dsp(pc, play, sizeof(play));
	int right = busy(pc) && pc_io_read(pc, 0x22e) == 0x7f;
	advance(pc->clock, 16 * bytes - 1);
	right &= busy(pc) && !*interrupts;
	advance(pc->clock, 1);
	right &= *interrupts == 1 && pc_io_read(pc, 0x22c) == 0 &&
			 pc_io_read(pc, 0x22e) == 0x7f && dma_count(pc) == 0xffff;
	advance(pc->clock, 1000);
	const int audible = heard(pc), due = on ? 16 * bytes * 441 / 10000 : 0;
	right &= replies(pc, 0xd8, on ? 0xff : 0, -1) && replies(pc, 0xe1, 3, 2) &&
			 *interrupts == 1 && abs(audible - due) <= on;
	if (!right) {
		fprintf(stderr, "High speed block of %d bytes failed: speaker=%d\n",
				bytes, on);
	}
	return !right;
}

static int fast_reset(PC* pc, unsigned long* interrupts, int command, int us) {
	const uint8_t play[] = {0xd1, 0x40, 240, 0x48, 127, 0, command};
	const uint8_t slow[] = {0x14, 3, 0};
	transfer(pc, 256, 0x59);
	dsp(pc, play, sizeof(play));
	advance(pc->clock, us);
	int right = busy(pc) == (command == 0x90 || us < 2048);
	right &= reset_card(pc) && !line;
	const unsigned left = dma_count(pc);
	heard(pc);
	*interrupts = 0;
	advance(pc->clock, 10000);
	right &= !*interrupts && dma_count(pc) == left && heard(pc) <= 1;
	if (us < 2048) {
		right &= replies(pc, 0xd8, 0xff, -1);
		transfer(pc, 128, 0x49);
		pc_io_write(pc, 0x22c, 0x91);
		advance(pc->clock, 2047);
		right &= !*interrupts;
		advance(pc->clock, 1);
		right &= *interrupts == 1 && abs(heard(pc) - 90) <= 1;
		right &= reset_card(pc);
	} else if (command == 0x90) {
		right &= replies(pc, 0xd8, 0xff, -1) && reset_card(pc);
	}
	*interrupts = 0;
	transfer(pc, 4, 0x49);
	dsp(pc, slow, sizeof(slow));
	advance(pc->clock, 362);
	right &= !*interrupts;
	advance(pc->clock, 1);
	right &= *interrupts == 1 && heard(pc) <= 1 && replies(pc, 0xd8, 0, -1);
	if (!right) {
		fprintf(stderr, "Reset %d us after %02x failed\n", us, command);
	}
	return !right;
}

static int switches(PC* pc, unsigned long* interrupts) {
	const uint8_t play[] = {0xd1, 0x40, 240, 0x14, 255, 0};
	*interrupts = 0;
	transfer(pc, 256, 0x49);
	dsp(pc, play, sizeof(play));
	heard(pc);
	int right = 1;
	for (int part = 0; part < 8; part++) {
		pc_io_write(pc, 0x22c, part & 1 ? 0xd3 : 0xd1);
		advance(pc->clock, 500);
		right &= abs(heard(pc) - (part & 1 ? 0 : 22)) <= 2;
	}
	advance(pc->clock, 95);
	right &= !*interrupts;
	advance(pc->clock, 1);
	right &= *interrupts == 1;
	if (!right) {
		fputs("Speaker switch during a transfer failed\n", stderr);
	}
	return !right;
}

static int high_speed(void) {
	const int lengths[] = {1, 2, 3, 16, 127, 128, 129, 256};
	const int times[] = {0, 1, 15, 16, 17, 1000, 2047, 2048, 5000};
	char ram[256];
	memset(ram, 0xc0, sizeof(ram));
	const long cycle = 0;
	GuestClock clock = {.counter = &cycle};
	PC pc = {.clock = &clock,
			 .sound = SOUND_SBPRO,
			 .isa_dma = i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
			 .isa_hdma = i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1)};
	unsigned long interrupts = 0;
	pc.sb16 = sb16_new(0x220, 5, 0x0302, pc.isa_dma, pc.isa_hdma, &interrupts,
					   interrupt, &clock);
	sb16_audio_boot(pc.sb16, clock.now);
	int failures = !reset_card(&pc);
	for (size_t i = 0; i < sizeof(lengths) / sizeof(*lengths); i++) {
		failures += fast_block(&pc, &interrupts, lengths[i], 1);
		failures += fast_block(&pc, &interrupts, lengths[i], 0);
	}
	for (size_t i = 0; i < sizeof(times) / sizeof(*times); i++) {
		failures += fast_reset(&pc, &interrupts, 0x90, times[i]);
		failures += fast_reset(&pc, &interrupts, 0x91, times[i]);
	}
	failures += switches(&pc, &interrupts);
	printf("sbpro high speed: %zu lengths, %zu resets, %d failures\n",
		   2 * sizeof(lengths) / sizeof(*lengths),
		   2 * sizeof(times) / sizeof(*times), failures);
	free(pc.sb16);
	free(pc.isa_dma);
	free(pc.isa_hdma);
	return failures != 0;
}

static int near(int level, int full, double db) {
	const double want = full * pow(10, db / 20);
	return db == 0 ? level == full : fabs(level - want) <= 1;
}

static int changed(PC* pc, const double before[2], const double after[2]) {
	int16_t audio[512 * 2] = {0};
	int turn = 0;
	sb16_dma_sync(pc->sb16);
	sb16_audio_callback(pc->sb16, (uint8_t*)audio, sizeof(audio));
	for (int i = 8; i < 440; i++) {
		const int16_t* now = &audio[2 * i];
		if (turn == 0 && near(now[0], 0x4000, after[0]) &&
			near(now[1], 0x4000, after[1])) {
			turn = i;
		}
		const double* want = turn ? after : before;
		if (!near(now[0], 0x4000, want[0]) || !near(now[1], 0x4000, want[1])) {
			fprintf(stderr, "Volume at frame %d: got=%d,%d expected %g,%g dB\n",
					i, now[0], now[1], want[0], want[1]);
			return 0;
		}
	}
	return turn;
}

static int mixed(PC* pc, PC* full, const double db[2]) {
	int loud = 0;
	for (int block = 0; block < 40; block++) {
		int16_t audio[64 * 2] = {0}, reference[64 * 2] = {0};
		mixer_callback(pc, (uint8_t*)audio, sizeof(audio));
		mixer_callback(full, (uint8_t*)reference, sizeof(reference));
		for (int i = 0; i < 128; i++) {
			loud += abs(reference[i]) > 1000;
			if (!near(audio[i], reference[i], db[i & 1]) ||
				reference[i] != reference[i ^ 1]) {
				fprintf(stderr, "FM volume: got=%d reference=%d at %g dB\n",
						audio[i], reference[i], db[i & 1]);
				return 0;
			}
		}
	}
	return loud > 0;
}

static int volumes(size_t index) {
	const int pro = cards[index].sound == SOUND_SBPRO;
	const struct {
		int reg, value;
		double pcm[2], fm[2];
	} steps[] = {{0x04, 0xf0, {0, pro ? -46 : -60}, {0, 0}},
				 {0x22, 0x0f, {pro ? -46 : -60, pro ? -46 : -60},
				  {pro ? -46 : -60, 0}},
				 {0x22, 0xff, {0, pro ? -46 : -60}, {0, 0}},
				 {0x04, 0xff, {0, 0}, {0, 0}},
				 {0x26, 0x90, {0, 0}, {pro ? -11 : -24, pro ? -46 : -60}},
				 {0x28, 0x33, {0, 0}, {pro ? -11 : -24, pro ? -46 : -60}},
				 {0x22, 0x90, {pro ? -11 : -24, pro ? -46 : -60},
				  {pro ? -22 : -48, pro ? -92 : -120}},
				 {0x00, 0x00, {0, 0}, {0, 0}}};
	const uint8_t play[] = {0xd1, 0x40, 216, 0x48, 255, 0, 0x1c};
	const uint8_t tone[][2] = {{0x01, 0x20}, {0x20, 0x21}, {0x23, 0x21},
							   {0x40, 0x3f}, {0x43, 0x00}, {0x60, 0xf0},
							   {0x63, 0xf0}, {0x80, 0x0f}, {0x83, 0x0f},
							   {0xa0, 0x98}, {0xb0, 0x31}};
	char ram[256];
	memset(ram, 0xc0, sizeof(ram));
	const long cycle = 0;
	GuestClock clock = {.counter = &cycle};
	PC pcs[2];
	unsigned long interrupts = 0;
	for (int i = 0; i < 2; i++) {
		PC* pc = &pcs[i];
		*pc = (PC){.clock = &clock,
				   .sound = cards[index].sound,
				   .isa_dma = i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
				   .isa_hdma = i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1),
				   .adlib = adlib_new(&clock),
				   .pcspk = pcspk_init(NULL)};
		pc->sb16 = sb16_new(0x220, 5, cards[index].version, pc->isa_dma,
							pc->isa_hdma, &interrupts, interrupt, &clock);
		sb16_audio_boot(pc->sb16, clock.now);
		for (size_t n = 0; n < sizeof(tone) / sizeof(*tone); n++) {
			pc_io_write(pc, 0x388, tone[n][0]);
			pc_io_write(pc, 0x389, tone[n][1]);
		}
	}
	PC* pc = &pcs[0];
	int failures = 0;
	const double* before = steps[7].pcm;
	for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); i++) {
		put(pc, steps[i].reg, steps[i].value);
		failures += !mixed(pc, &pcs[1], steps[i].fm);
	}
	advance(&clock, 1000000);
	int16_t silence[2048] = {0};
	for (int i = 0; i < 100; i++) {
		sb16_audio_callback(pc->sb16, (uint8_t*)silence, sizeof(silence));
	}
	transfer(pc, 256, 0x59);
	dsp(pc, play, sizeof(play));
	for (size_t i = 0; i < sizeof(steps) / sizeof(*steps); i++) {
		const int at = 1000 + (int)i * 777;
		advance(&clock, at);
		put(pc, steps[i].reg, steps[i].value);
		advance(&clock, 10000 - at);
		const int turn = changed(pc, before, steps[i].pcm);
		const int same = before[0] == steps[i].pcm[0] &&
						 before[1] == steps[i].pcm[1];
		failures += same ? turn != 8 : abs(turn - at * 441 / 10000) > 3;
		if (!same && abs(turn - at * 441 / 10000) > 3) {
			fprintf(stderr, "Volume %02x=%02x after %d us changed frame %d\n",
					steps[i].reg, steps[i].value, at, turn);
		}
		before = steps[i].pcm;
	}
	failures += interrupts != 80000 / 40 / 256;
	put(pc, 0x22, 0);
	sb16_audio_boot(pc->sb16, clock.now);
	pc_io_write(pc, 0x224, 0x22);
	failures += pc_io_read(pc, 0x225) != 0xff;
	printf("%s volumes: %zu changes, %d failures\n", cards[index].name,
		   sizeof(steps) / sizeof(*steps), failures);
	for (int i = 0; i < 2; i++) {
		adlib_free(pcs[i].adlib);
		free(pcs[i].pcspk);
		free(pcs[i].sb16);
		free(pcs[i].isa_dma);
		free(pcs[i].isa_hdma);
	}
	return failures != 0;
}

static int sequences(size_t index, unsigned seconds) {
	if (waveforms(index)) {
		return 1;
	}
	static char ram[1 << 20];
	memset(ram, 0, sizeof(ram));
	unsigned long interrupts = 0;
	I8257State* dma[] = {i8257_new(ram, sizeof(ram), 0, 0x80, 0x480, 0),
						 i8257_new(ram, sizeof(ram), 0xc0, 0x88, 0x488, 1)};
	const long cycle = 0;
	GuestClock clock = {.counter = &cycle};
	SB16State* card = sb16_new(0x220, 5, cards[index].version, dma[0], dma[1],
							   &interrupts, interrupt, &clock);
	sb16_audio_boot(card, clock.now);
	PC pc = {.clock = &clock,
			 .sound = cards[index].sound,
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
	if (pc.sound == SOUND_SBPRO) {
		pc_io_write(&pc, 0x22c, 0xd1);
	}
	const uint8_t commands[] = {0xc0, 0xb0, 0x14};
	for (size_t i = pc.sound == SOUND_SB16 ? 0 : 2; i < sizeof(commands); i++) {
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
	set_rate(&pc, 8000);
	for (size_t i = 0; i < sizeof(timers) / sizeof(*timers); i++) {
		interrupts = 0;
		pc_io_write(&pc, 0x22c, timers[i].command);
		if (timers[i].command == 0x80) {
			pc_io_write(&pc, 0x22c, timers[i].count & 255);
			pc_io_write(&pc, 0x22c, timers[i].count >> 8);
		}
		clock.now += (timers[i].delay - 1) * 1000;
		if (pending(&pc) || interrupts) {
			fprintf(stderr, "Early %02x interrupt\n", timers[i].command);
			return 1;
		}
		clock.now += 1000;
		if (pending(&pc) != 1 || interrupts != 1) {
			fprintf(stderr, "Missing %02x interrupt\n", timers[i].command);
			return 1;
		}
		pc_io_read(&pc, 0x22f);
		if (pending(&pc) != 1) {
			fputs("22F acknowledged an 8-bit IRQ\n", stderr);
			return 1;
		}
		pc_io_read(&pc, 0x22e);
		if (pending(&pc) || interrupts != 1) {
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
					if (pc.sound == SOUND_SBPRO) {
						pc_io_write(&pc, 0x224, 0x0e);
						pc_io_write(&pc, 0x225, value);
					}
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
	printf("sound stress %s: %lu steps, %lu interrupts\n", cards[index].name,
		   steps, interrupts);
	adlib_free(pc.adlib);
	free(card);
	free(dma[0]);
	free(dma[1]);
	return !interrupts;
}

int main(int argc, char** argv) {
	const unsigned seconds = argc > 1 ? atoi(argv[1]) : 0;
	if (stereo() || high_speed() || volumes(0) || volumes(1)) {
		return 1;
	}
	for (size_t card = 0; card < sizeof(cards) / sizeof(*cards); card++) {
		if (sequences(card, seconds)) {
			return 1;
		}
	}
	return 0;
}
