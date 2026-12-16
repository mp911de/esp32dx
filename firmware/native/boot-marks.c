#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"
#include "trace.h"

enum {
	SECTOR = 512,
	DISK_BYTES = 8 * 1024 * 1024,
	FLOPPY_BYTES = 1440 * 1024,
	DISK_MARK = 42,
	FLOPPY_MARK = 43,
	FIRST_DISK = 0x80,
	BIOS_LIMIT_MS = 2000,
	PATH = 1024,
};

static Machine* machine;
static int marks[4];
static uint64_t at[4];
static int count;

void trace_send(TraceEvent event, unsigned value) {
	if (event == TRACE_BIOS_START) {
		count = 0;
	} else if (event == TRACE_MARK && count < 4) {
		at[count] = machine_load(machine).clocks;
		marks[count++] = (int)value;
	}
}

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static bool write_image(const char* path, long size, unsigned char mark) {
	unsigned char sector[SECTOR] = {0xb0, mark, 0xba, 0x10, 0x89,
									0xee, 0xf4, 0xeb, 0xfd};
	sector[SECTOR - 2] = 0x55;
	sector[SECTOR - 1] = 0xaa;
	FILE* file = fopen(path, "wb");
	if (file == NULL) {
		return false;
	}
	const bool written = fwrite(sector, sizeof(sector), 1, file) == 1 &&
						 fseek(file, size - 1, SEEK_SET) == 0 &&
						 fputc(0, file) == 0;
	return fclose(file) == 0 && written;
}

static bool boots(const char* what, int drive, int mark) {
	const uint64_t begin = machine_load(machine).clocks;
	const uint64_t second = machine_speed("default")->clock_hz;
	while (count < 2 && machine_load(machine).clocks - begin < 60 * second) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			break;
		}
	}
	const uint64_t bios_ms = count > 0 ? (at[0] - begin) * 1000 / second : 0;
	const bool passed = count == 2 && marks[0] == drive && marks[1] == mark &&
						bios_ms < BIOS_LIMIT_MS;
	printf("%s %s: %d marks, drive %02x, program %d, BIOS took %llu ms\n",
		   passed ? "ok  " : "FAIL", what, count, count > 0 ? marks[0] : 0,
		   count > 1 ? marks[1] : 0, (unsigned long long)bios_ms);
	return passed;
}

int main(int argc, char** argv) {
	if (argc != 4) {
		return 2;
	}
	char disk[PATH];
	char floppy[PATH];
	(void)snprintf(disk, sizeof(disk), "%s/boot-marks-disk.img", argv[3]);
	(void)snprintf(floppy, sizeof(floppy), "%s/boot-marks-floppy.img", argv[3]);
	if (!write_image(disk, DISK_BYTES, DISK_MARK) ||
		!write_image(floppy, FLOPPY_BYTES, FLOPPY_MARK)) {
		return 1;
	}
	MachineConfig config = {.hardware = {.bios = argv[1],
										 .vga_bios = argv[2],
										 .mem_size = 16 * 1024 * 1024,
										 .vga_mem_size = 2 * 1024 * 1024,
										 .width = 720,
										 .height = 480,
										 .cpu_gen = 3,
										 .fill_cmos = 1},
							.boot = {.disk = disk},
							.hold_reset = true};
	uint32_t* pixels = calloc(720 * 480, sizeof(*pixels));
	if (pixels == NULL) {
		return 1;
	}
	machine = machine_new(&config, redraw, NULL, pixels);
	if (machine == NULL || machine_boot(machine, config.boot) != 0 ||
		!boots("empty Drive A starts the hard disk", FIRST_DISK, DISK_MARK)) {
		return 1;
	}
	if (machine_floppy(machine, floppy, false) != 0 ||
		machine_boot(machine, config.boot) != 0 ||
		!boots("a floppy in Drive A starts first", 0, FLOPPY_MARK)) {
		return 1;
	}
	return machine_floppy(machine, NULL, false) != 0 ||
		   machine_boot(machine, config.boot) != 0 ||
		   !boots("an ejected floppy starts the hard disk again", FIRST_DISK,
				  DISK_MARK);
}
