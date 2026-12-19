#include "machine-internal.h"
#include "audio.h"
#include "sound.h"

#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static uint64_t nanoseconds(void) {
	struct timespec time;
	(void)clock_gettime(CLOCK_MONOTONIC, &time);
	return (uint64_t)time.tv_sec * 1000000000 + (uint64_t)time.tv_nsec;
}

static void ramp(PC* pc) {
	for (int i = 0; i < 384; i++) {
		pc->phys_mem[0x8000 + i] = i % 128;
	}
	i8257_write_cont(pc->isa_dma, 4, 0, 1);
	i8257_write_chan(pc->isa_dma, 2, 0, 1);
	i8257_write_chan(pc->isa_dma, 2, 0x80, 1);
	i8257_write_chan(pc->isa_dma, 3, 127, 1);
	i8257_write_chan(pc->isa_dma, 3, 1, 1);
	i8257_write_cont(pc->isa_dma, 3, 0x49, 1);
	i8257_write_cont(pc->isa_dma, 2, 1, 1);
	const uint8_t commands[] = {0x41, 0xac, 0x44, 0xc0, 0, 127, 1};
	for (size_t i = 0; i < sizeof(commands); i++) {
		sb16_dsp_write(pc->sb16, 0x22c, commands[i]);
	}
}

static int frame_wrap(Machine* machine) {
	MachineAudio* audio = &machine->audio;
	audio->playback_frame = UINT32_MAX;
	audio->changes[0] = (AudioLevelChange){UINT32_MAX - 1, {100, 100}};
	audio->changes[1] = (AudioLevelChange){0, {200, 200}};
	audio->count = 2;
	int16_t samples[4];
	machine_sound(machine, samples, 2);
	if (samples[0] != 100 || samples[1] != 100 ||
		samples[2] != 200 || samples[3] != 200 || audio->count) {
		fprintf(stderr, "Audio level changes crossed the frame wrap out of order\n");
		return 1;
	}
	return 0;
}

static int resets(Machine* machine) {
	const int counts[] = {0, 5, 20, 50};
	int failures = 0, boots = 0;
	for (size_t n = 0; n < sizeof(counts) / sizeof(*counts); n++) {
		while (boots < counts[n]) {
			for (int i = 0; i < 12; i++) {
				if (machine_step(machine) != MACHINE_RUNNING) {
					return 1;
				}
			}
			machine_reset(machine);
			boots++;
		}
		ramp(machine_pc(machine));
		int frames = 0, errors = 0, silent = 0;
		while (frames < 384) {
			if (machine_step(machine) != MACHINE_RUNNING) {
				return 1;
			}
			if (machine_claim_guest_audio_block(machine)) {
				int16_t audio[MACHINE_SOUND_FRAMES * 2];
				machine_sound(machine, audio, MACHINE_SOUND_FRAMES);
				for (int i = 0; i < MACHINE_SOUND_FRAMES; i++, frames++) {
					int want = (frames % 128 - 128) * 256;
					errors += audio[2 * i] != want || audio[2 * i + 1] != want;
					silent += !audio[2 * i] && !audio[2 * i + 1];
				}
			}
		}
		printf("resets=%d frames=%d silent=%d mismatches=%d\n",
			   boots, frames, silent, errors);
		failures += errors;
	}
	return failures || machine_missing_audio_frames(machine);
}

static int heard(Machine* machine) {
	int loud = 0;
	for (int blocks = 0; blocks < 100;) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			return -1;
		}
		if (machine_claim_guest_audio_block(machine)) {
			int16_t audio[MACHINE_SOUND_FRAMES * 2];
			machine_sound(machine, audio, MACHINE_SOUND_FRAMES);
			for (int i = 0; i < MACHINE_SOUND_FRAMES * 2; i++) {
				loud += audio[i] != 0;
			}
			blocks++;
		}
	}
	return loud;
}

static int speaker_reset(Machine* machine) {
	PC* pc = machine_pc(machine);
	i8254_ioport_write(pc->pit, 3, 0xb6);
	i8254_ioport_write(pc->pit, 2, 0xff);
	i8254_ioport_write(pc->pit, 2, 0);
	pcspk_ioport_write(pc->pcspk, 3);
	const int before = heard(machine);
	machine_reset(machine);
	const int after = heard(machine);
	printf("speaker reset: %d samples sound before, %d after\n", before, after);
	return before <= 0 || after != 0;
}

static int pull_ahead(Machine* machine) {
	int failures = 0;
	ramp(machine_pc(machine));
	for (int i = 0; i < 32; i++) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			return 1;
		}
	}
	int16_t audio[256];
	machine_sound(machine, audio, 128);
	const uint64_t missing = machine_missing_audio_frames(machine);
	printf("pull ahead requested=128 due=90 missing=%" PRIu64 "\n", missing);
	for (int i = 0; i < 128; i++) {
		int want = i < 90 ? (i - 128) * 256 : 0;
		failures += audio[2 * i] != want || audio[2 * i + 1] != want;
	}
	if (machine_step(machine) != MACHINE_RUNNING) {
		return 1;
	}
	machine_sound(machine, audio, 1);
	return failures || missing != 38 || machine_missing_audio_frames(machine) != 38 ||
		   audio[0] != (90 - 128) * 256 || audio[1] != audio[0];
}

static int slow_guest(Machine* machine, unsigned slice, unsigned percent) {
	Sound ring = {0};
	int16_t audio[SOUND_BLOCK * 2];
	unsigned audible = 0;
	for (uint64_t us = slice; us <= 4000000; us += slice) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			return 1;
		}
		while (machine_claim_guest_audio_block(machine)) {
			machine_sound(machine, audio, MACHINE_SOUND_FRAMES);
			sound_write(&ring, audio, MACHINE_SOUND_FRAMES);
		}
		PC* pc = machine_pc(machine);
		bool playing = pc->phys_mem[0x501] == 1;
		uint64_t due = us * SOUND_RATE * 100 / (1000000 * percent);
		while (ring.counters.output + SOUND_BLOCK <= due) {
			sound_read(&ring, audio, SOUND_BLOCK);
			if (playing) {
				for (int i = 0; i < SOUND_BLOCK; i++) {
					audible += audio[2 * i] != 0 && audio[2 * i] == audio[2 * i + 1];
				}
			}
		}
		if (playing && pc->phys_mem[0x500] == 1) {
			printf("Guest %u%% DMA complete, audible mono frames=%u shortfall=%" PRIu64 "\n",
				   percent, audible,
				   machine_missing_audio_frames(machine));
			return audible <= 10000 || ring.counters.overruns || machine_missing_audio_frames(machine);
		}
	}
	return 1;
}

int main(int argc, char** argv) {
	if (argc != 9 && argc != 10) {
		return 2;
	}
	const unsigned block = (unsigned)strtoul(argv[5], NULL, 10);
	const unsigned slice = (unsigned)strtoul(argv[6], NULL, 10);
	const bool blaster = strncmp(argv[8], "sb", 2) == 0;
	const bool pro = strncmp(argv[8], "sbpro", 5) == 0;
	const char* digits = argv[8] + (pro ? 5 : 2);
	const unsigned frequency = blaster && *digits != '\0'
		? (unsigned)strtoul(digits, NULL, 10) : 11025;
	if (frequency != 11025 && frequency != 8000 && frequency != 22000) {
		return 2;
	}
	if ((block != 64 && block != 128 && block != 512) ||
		(slice != 64 && slice != 512) || machine_speed(argv[7]) == NULL) {
		return 2;
	}
	MachineConfig config = {.hardware = {.bios = argv[1], .vga_bios = argv[2],
		.floppy = argv[3], .mem_size = 16 * 1024 * 1024,
		.vga_mem_size = 2 * 1024 * 1024, .width = 720, .height = 480,
		.cpu_gen = 3, .fill_cmos = 1,
		.sound = pro ? SOUND_SBPRO : SOUND_SB16},
		.boot.clock = machine_speed(argv[7]), .slice_us = slice};
	uint16_t* pixels = calloc(720 * 480, sizeof(*pixels));
	if (pixels == NULL) {
		return 1;
	}
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	if (!machine) {
		return 1;
	}
	if (!strcmp(argv[8], "frame-wrap")) {
		return frame_wrap(machine);
	}
	if (!strcmp(argv[8], "resets")) {
		return resets(machine);
	}
	if (!strcmp(argv[8], "speaker-reset")) {
		return speaker_reset(machine);
	}
	if (!strcmp(argv[8], "ahead")) {
		return pull_ahead(machine);
	}
	if (!strcmp(argv[8], "80") || !strcmp(argv[8], "95")) {
		return slow_guest(machine, slice, (unsigned)atoi(argv[8]));
	}
	Audio audio;
	const char* wave = strcmp(argv[4], "-") == 0 ? NULL : argv[4];
	const char* trace = argc == 10 ? argv[9] : NULL;
	if (audio_open(&audio, machine_pc(machine), wave, trace)) {
		return 1;
	}
	uint64_t steps = 0, produced = 0, active = 0, cost = 0, calls = 0;
	uint64_t started = 0, irq = 0;
	int16_t samples[512 * 2];
	while (steps * slice < 4000000 ||
		   (blaster && started && steps * slice < 8000000 &&
			(!irq || produced * 1000000 < irq * SOUND_RATE + 1000000ULL * block))) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			return 1;
		}
		machine_draw(machine);
		steps++;
		PC* pc = machine_pc(machine);
		if (pc->phys_mem[0x501] == 1 && started == 0) {
			started = steps * slice;
		}
		if (pc->phys_mem[0x500] == 1 && irq == 0) {
			irq = steps * slice;
		}
		const uint64_t due = steps * slice * SOUND_RATE / 1000000;
		while (due - produced >= block) {
			const uint64_t before = nanoseconds();
			machine_sound(machine, samples, block);
			const uint64_t elapsed = nanoseconds() - before;
			bool nonzero = false;
			unsigned char bytes[512 * 4];
			for (unsigned i = 0; i < block * 2; i++) {
				active += samples[i] != 0;
				nonzero |= samples[i] != 0;
				bytes[i * 2] = (unsigned char)samples[i];
				bytes[i * 2 + 1] = (unsigned char)((uint16_t)samples[i] >> 8);
			}
			if (nonzero) {
				cost += elapsed;
				calls++;
			}
			if (audio.wave && fwrite(bytes, 4, block, audio.wave) != block) {
				return 1;
			}
			audio.frames += block;
			produced += block;
		}
	}
	const int failed = audio_close(&audio);
	printf("sound slice=%u block=%u speed=%s frames=%" PRIu64
		   " active=%" PRIu64 " calls=%" PRIu64 " ns/call=%" PRIu64
		   " start=%" PRIu64 " irq=%" PRIu64 "\n", slice, block, argv[7],
		   produced, active, calls, calls != 0 ? cost / calls : 0, started, irq);
	const uint64_t tolerance = 2 * slice;
	const uint64_t expected = 4096 * 1000000ULL / frequency;
	if (blaster && (irq < started || irq - started + tolerance < expected ||
		irq - started > expected + tolerance)) {
		fprintf(stderr, "FAIL SB DMA duration=%" PRIu64 " expected=%" PRIu64 " tolerance=%" PRIu64 "\n",
			irq - started, expected, tolerance);
		return 1;
	}
	if (strcmp(argv[8], "adlib") == 0) {
		static const uint8_t sustain[][2] = {
			{0x20, 0x21}, {0x23, 0x21}, {0xb0, 0x11}, {0xb0, 0x31}
		};
		for (size_t i = 0; i < sizeof(sustain) / sizeof(sustain[0]); i++) {
			adlib_write(machine_pc(machine)->adlib, 0x388, sustain[i][0]);
			adlib_write(machine_pc(machine)->adlib, 0x389, sustain[i][1]);
		}
		const uint64_t before = nanoseconds();
		for (unsigned i = 0; i < 100000; i++) {
			machine_sound(machine, samples, block);
		}
		const uint64_t elapsed = nanoseconds() - before;
		bool sustained = false;
		for (unsigned i = 0; i < block * 2; i++) {
			sustained |= samples[i] != 0;
		}
		if (!sustained) {
			fputs("FAIL sound benchmark voice did not sustain\n", stderr);
			return 1;
		}
		printf("benchmark active AdLib block=%u calls=100000 ns/call=%" PRIu64
			" ns/frame=%.2f\n", block, elapsed / 100000,
			(double)elapsed / (100000 * block));
	}
	free(pixels);
	return failed || started == 0 || active < 1000;
}
