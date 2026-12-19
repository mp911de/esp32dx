#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "text-request.h"
#include "framebuffer.h"
#include "machine-core.h"
#include "text-screen.h"

enum {
	CANVAS_WIDTH = 1024,
	CANVAS_HEIGHT = 768,
	STAGES = 10,
	HOLD_STEPS = 300,
	BLINKS_WHILE_STILL = 4,
	RESET_STEPS = 40
};

static Machine* machine;
static Framebuffer* framebuffer;
static TextScreen text;

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void require(int condition, unsigned int stage, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL stage %u: %s\n", stage, message);
		exit(1);
	}
}

static uint64_t hash(uint64_t value, const void* bytes, size_t length) {
	const uint8_t* byte = bytes;
	for (size_t i = 0; i < length; i++) {
		value = (value ^ byte[i]) * 1099511628211ULL;
	}
	return value;
}

static MachineState step(void) {
	const MachineState state = machine_step(machine);
	machine_draw(machine);
	return state;
}

static unsigned int drawn(void) { return atomic_load(&framebuffer->drawn); }

static uint64_t canvas_hash(void) {
	return hash(14695981039346656037ULL, framebuffer->canvas,
				(size_t)CANVAS_WIDTH * CANVAS_HEIGHT * sizeof(*framebuffer->canvas));
}

static void acknowledge(unsigned int stage, bool held) {
	FramebufferView view;
	require(!held || framebuffer_read_begin(framebuffer, &view), stage,
			"the reader was refused between steps");
	if (held) {
		vga_mark(machine_pc(machine)->vga, 0, 1);
	}
	const uint64_t before = canvas_hash();
	const unsigned int drawn_before = drawn();
	machine_pc(machine)->phys_mem[0x501] = (char)stage;
	for (int i = 0; i < HOLD_STEPS; i++) {
		require(step() == MACHINE_RUNNING, stage, "the Guest stopped");
	}
	if (!held) {
		require(drawn() - drawn_before <= BLINKS_WHILE_STILL, stage,
				"a still screen was drawn again");
		step();
		return;
	}
	require(drawn() == drawn_before, stage,
			"the Guest drew while a reader held the picture");
	require(machine_redraw_pending(machine), stage,
			"no retrace came while the reader held the picture");
	require(canvas_hash() == before, stage,
			"the Guest wrote the canvas while a reader held it");
	_Atomic(TextScreen*) request = &text;
	require(guest_serve_text_request(machine, &request) && request == NULL, stage,
			"a text request waited for a reader of the picture");
	require(!guest_serve_text_request(machine, &request), stage,
			"a served text request was served twice");
	require(canvas_hash() == before, stage,
			"the text request wrote the canvas while a reader held it");
	framebuffer_read_end(framebuffer);
	require(step() == MACHINE_RUNNING && drawn() == drawn_before + 1, stage,
			"the due picture was not drawn on the first step after release");
}

static void reset(void) {
	const uint64_t before = canvas_hash();
	machine_reset(machine);
	for (int i = 0; i < RESET_STEPS; i++) {
		require(step() == MACHINE_RUNNING, STAGES, "the reset Guest stopped");
	}
	const uint64_t after = canvas_hash();
	vga_refresh(machine_pc(machine)->vga, redraw, NULL, 1);
	require(after != before && canvas_hash() == after, STAGES,
			"the picture from before the Guest reset stayed");
}

int main(int argc, char** argv) {
	if (argc != 5 || (strcmp(argv[4], "free") && strcmp(argv[4], "held"))) {
		fprintf(stderr,
				"usage: picture-machine bios vgabios floppy free|held\n");
		return 2;
	}
	const bool held = strcmp(argv[4], "held") == 0;
	MachineConfig config = {.hardware = {.bios = argv[1],
								   .vga_bios = argv[2],
								   .floppy = argv[3],
								   .mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = CANVAS_WIDTH,
								   .height = CANVAS_HEIGHT,
								   .cpu_gen = 3,
								   .fill_cmos = 1}};
	uint16_t* canvas =
		calloc((size_t)CANVAS_WIDTH * CANVAS_HEIGHT, sizeof(*canvas));
	if (!canvas) {
		return 1;
	}
	machine = machine_new(&config, redraw, NULL, canvas);
	if (!machine) {
		return 1;
	}
	framebuffer = machine_framebuffer(machine);
	PC* pc = machine_pc(machine);
	uint64_t steps = 0;
	for (unsigned int stage = 1; stage <= STAGES; stage++) {
		while ((unsigned char)pc->phys_mem[0x500] != stage) {
			require(step() == MACHINE_RUNNING && ++steps < 200000, stage,
					"the probe did not publish the mode");
		}
		acknowledge(stage, held);
	}
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	uint64_t digest =
		hash(14695981039346656037ULL, pc->phys_mem, (size_t)config.hardware.mem_size);
	digest = hash(digest, cpu.gpr, sizeof(cpu.gpr));
	digest = hash(digest, &cpu.ip, sizeof(cpu.ip));
	digest = hash(digest, &cpu.flags, sizeof(cpu.flags));
	const unsigned int skipped = atomic_load(&framebuffer->skipped);
	printf(
		"picture-machine %s: Guest digest %016llx at %llu us, %u drawn, "
		"%u skipped\n",
		argv[4], (unsigned long long)digest,
		(unsigned long long)machine_clock_us(), drawn(), skipped);
	reset();
	if (held && skipped == 0) {
		fprintf(stderr, "FAIL the held reader never made the Guest skip\n");
		return 1;
	}
	return 0;
}
