#include <errno.h>
#include <malloc/malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "machine.h"
#include "storage-io.h"

enum { WIDTH = 720, HEIGHT = 480 };

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL construction recovery: %s\n", message);
		exit(1);
	}
}

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

int main(int argc, char** argv) {
	require(
		argc == 5,
		"usage: storage-construction-test MODE BIOS VGA_BIOS WORK_DIRECTORY");
	(void)setvbuf(stderr, NULL, _IONBF, 0);
	(void)setvbuf(stdout, NULL, _IONBF, 0);
	require(storage_init(argv[4]) == 0, "initialize root");
	char disk[1024];
	char missing[1024];
	char empty[1024];
	(void)snprintf(disk, sizeof(disk), "%s/disk.img", argv[4]);
	(void)snprintf(missing, sizeof(missing), "%s/missing.img", argv[4]);
	(void)snprintf(empty, sizeof(empty), "%s/empty.bin", argv[4]);
	FILE* file = fopen(disk, "wb");
	require(file != NULL, "create disk");
	unsigned char sector[512] = {0};
	require(fwrite(sector, 1, sizeof(sector), file) == sizeof(sector),
			"seed disk");
	require(fclose(file) == 0, "close disk");
	file = fopen(empty, "wb");
	require(file != NULL && fclose(file) == 0, "create empty BIOS");
	require(fopen(missing, "rb") == NULL, "missing file exists");
	uint16_t* pixels = calloc((size_t)WIDTH * HEIGHT, sizeof(*pixels));
	require(pixels != NULL, "allocate framebuffer");
	MachineConfig config = {.hardware = {.mem_size = 4 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = WIDTH,
								   .height = HEIGHT,
								   .cpu_gen = 3,
								   .fill_cmos = 1,
								   .bios = argv[2],
								   .vga_bios = argv[3]}};
	config.boot.disk = disk;
	if (strcmp(argv[1], "disk") == 0) {
		config.boot.disk = missing;
	} else if (strcmp(argv[1], "floppy") == 0) {
		config.hardware.floppy = missing;
	} else if (strcmp(argv[1], "empty-floppy") == 0) {
		config.hardware.floppy = empty;
	} else if (strcmp(argv[1], "bios") == 0) {
		config.hardware.bios = missing;
	} else if (strcmp(argv[1], "empty-bios") == 0) {
		config.hardware.bios = empty;
	} else {
		require(false, "unknown mode");
	}
	const time_t epoch = 0;
	struct tm calendar;
	(void)gmtime_r(&epoch, &calendar);
	malloc_statistics_t before;
	malloc_statistics_t after;
	malloc_zone_statistics(NULL, &before);
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	require(machine == NULL, "invalid media did not reject construction");
	malloc_zone_statistics(NULL, &after);
	if (after.size_in_use != before.size_in_use) {
		(void)fprintf(
			stderr, "Heap before=%zu after=%zu difference=%lld.\n",
			before.size_in_use, after.size_in_use,
			(long long)after.size_in_use - (long long)before.size_in_use);
	}
	require(after.size_in_use == before.size_in_use,
			"failed construction left heap allocations");
	file = fopen(disk, "r+b");
	require(file != NULL, "failed construction left disk locked");
	require(fclose(file) == 0, "close recovered disk");
	free(pixels);
	(void)printf(
		"PASS construction recovery: %s returns NULL, reclaims heap and "
		"unlocks media.\n",
		argv[1]);
	return 0;
}
