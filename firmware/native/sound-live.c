#include "audio.h"
#include "machine-internal.h"

#include <stdlib.h>
#include <string.h>
#include <time.h>

enum { HALTED_PASS_NS = 1000, GIVE_UP_S = 30 };

static const long* counter;
static uint32_t counted;
static uint64_t steps_per_second;
static uint64_t remainder_ns;
static uint64_t wall_ns;

int native_live_usleep(unsigned us);

static void spend(uint64_t ns) { wall_ns += ns; }

uint64_t machine_clock_us(void) {
	if (counter != NULL) {
		const uint32_t steps = (uint32_t)*counter - counted;
		counted += steps;
		const uint64_t scaled = steps * UINT64_C(1000000000) + remainder_ns;
		remainder_ns = scaled % steps_per_second;
		spend(scaled / steps_per_second);
	}
	return wall_ns / 1000;
}

void machine_clock_wait(uint64_t due_us) {
	const uint64_t now = machine_clock_us();
	if (due_us >= now + 1000) {
		spend((due_us - now) / 1000 * 1000000);
	}
}

int native_live_usleep(unsigned us) {
	(void)us;
	spend(HALTED_PASS_NS);
	return 0;
}

static uint64_t guest_now(void) {
	uint64_t us = 0;
	return machine_guest_us(&us) ? us : machine_clock_us();
}

uint32_t get_uticks(void) { return (uint32_t)guest_now(); }

time_t native_time(time_t* result) {
	const time_t seconds = (time_t)(946684800 + machine_clock_us() / 1000000);
	if (result != NULL) {
		*result = seconds;
	}
	return seconds;
}

int native_clock_gettime(clockid_t clock_id, struct timespec* result) {
	(void)clock_id;
	const uint64_t now = guest_now();
	result->tv_sec = (time_t)(now / 1000000);
	result->tv_nsec = (long)(now % 1000000) * 1000;
	return 0;
}

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

int main(int argc, char** argv) {
	if (argc != 8) {
		(void)fprintf(stderr, "Usage: sound-live BIOS VGABIOS IMAGE WAV STEPS_PER_SECOND DRAW_US SECONDS\n");
		return 2;
	}
	steps_per_second = strtoull(argv[5], NULL, 10);
	const uint64_t draw_ns = strtoull(argv[6], NULL, 10) * 1000;
	const uint64_t wanted = strtoull(argv[7], NULL, 10) * MACHINE_SOUND_RATE;
	uint16_t* pixels = calloc(720 * 480, sizeof(*pixels));
	if (steps_per_second == 0 || wanted == 0 || pixels == NULL) {
		return 2;
	}
	const MachineConfig config = {.hardware = {.bios = argv[1], .vga_bios = argv[2],
		.floppy = argv[3], .mem_size = 16 * 1024 * 1024,
		.vga_mem_size = 2 * 1024 * 1024, .width = 720, .height = 480,
		.cpu_gen = 3, .fill_cmos = 1},
		.boot.clock = machine_speed("default"), .slice_us = 512};
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	if (machine == NULL) {
		return 1;
	}
	counter = machine->cpu.timers.counter;
	counted = (uint32_t)*counter;
	Audio audio;
	if (audio_open(&audio, machine_pc(machine), argv[4], NULL)) {
		return 1;
	}
	uint64_t recorded = 0;
	int16_t block[MACHINE_SOUND_FRAMES * 2];
	while (recorded < wanted) {
		if (machine_clock_us() > UINT64_C(1000000) * GIVE_UP_S ||
			machine_step(machine) != MACHINE_RUNNING) {
			(void)fprintf(stderr, "The Guest never played the signal\n");
			return 1;
		}
		spend(draw_ns);
		while (machine_claim_guest_audio_block(machine)) {
			if (machine_pc(machine)->phys_mem[0x500] != 1) {
				machine_sound(machine, block, MACHINE_SOUND_FRAMES);
				continue;
			}
			recorded += MACHINE_SOUND_FRAMES;
			if (audio_step(&audio, machine,
						   recorded * 1000000 / MACHINE_SOUND_RATE + 1)) {
				return 1;
			}
		}
	}
	return audio_close(&audio);
}
