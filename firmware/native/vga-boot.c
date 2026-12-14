#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static int cells(const PC* pc, unsigned character, unsigned attribute) {
	const unsigned char* vga = (const unsigned char*)pc->vga_mem;
	for (int i = 0; i < 80 * 25; i++) {
		if (vga[4 * i] != character || vga[4 * i + 1] != attribute) {
			fprintf(stderr, "FAIL cell %d has %02x/%02x, expected %02x/%02x\n",
					i, vga[4 * i], vga[4 * i + 1], character, attribute);
			return 1;
		}
	}
	printf("2000 VGA cells match %02x/%02x\n", character, attribute);
	return 0;
}

int main(int argc, char** argv) {
	if (argc != 5 ||
		(strcmp(argv[4], "device") && strcmp(argv[4], "headless"))) {
		return 2;
	}
	MachineConfig config = {.hardware = {.bios = argv[1],
								   .vga_bios = argv[2],
								   .floppy = argv[3],
								   .mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = 720,
								   .height = 480,
								   .cpu_gen = 3,
								   .fill_cmos = 1},
							.hold_reset = !strcmp(argv[4], "device")};
	uint32_t* pixels = calloc(720 * 480, sizeof(*pixels));
	if (!pixels) {
		return 1;
	}
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	if (!machine || (config.hold_reset && machine_boot(machine, config.boot))) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	const uint64_t deadline = machine_clock_us() + 60000000;
	while (pc->phys_mem[0x500] != 1) {
		if (machine_step(machine) != MACHINE_RUNNING ||
			machine_clock_us() > deadline) {
			fprintf(stderr, "FAIL display probe did not publish text mode\n");
			return 1;
		}
	}
	printf("%s boot\n", argv[4]);
	return cells(pc, 0xdb, 0x0f) || machine_boot(machine, config.boot) ||
		   cells(machine_pc(machine), 0, 0);
}
