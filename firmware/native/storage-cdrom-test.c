#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"
#include "storage-io.h"

enum { WIDTH = 720, HEIGHT = 480, ERROR_STATUS = 1, DATA_STATUS = 8 };

static void require(bool valid, const char* message) {
	if (!valid) {
		(void)fprintf(stderr, "FAIL empty CD-ROM: %s\n", message);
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

static unsigned packet(IDEIFState* ide, const unsigned char command[12],
					   unsigned char* reply, size_t length) {
	ide_ioport_write(ide, 1, 0);
	ide_ioport_write(ide, 4, 0xff);
	ide_ioport_write(ide, 5, 0xff);
	ide_ioport_write(ide, 7, 0xa0);
	require((ide_status_read(ide) & DATA_STATUS) != 0,
			"drive did not accept packet");
	for (size_t word = 0; word < 6; word++) {
		ide_data_writew(ide, command[word * 2] | command[word * 2 + 1] << 8);
	}
	const unsigned status = ide_ioport_read(ide, 7);
	if ((status & ERROR_STATUS) != 0) {
		return status;
	}
	if (length != 0) {
		require((status & DATA_STATUS) != 0, "packet returned no data");
		for (size_t byte = 0; byte < length; byte += 2) {
			const uint32_t word = ide_data_readw(ide);
			reply[byte] = (unsigned char)word;
			reply[byte + 1] = (unsigned char)(word >> 8);
		}
	}
	return status;
}

static void sense(IDEIFState* ide, unsigned key, unsigned asc) {
	const unsigned char command[12] = {0x03, 0, 0, 0, 18};
	unsigned char reply[18];
	require((packet(ide, command, reply, sizeof(reply)) & ERROR_STATUS) == 0,
			"REQUEST SENSE failed");
	require((reply[2] & 15) == key && reply[12] == asc,
			"wrong sense key or additional sense code");
}

static bool ready(IDEIFState* ide) {
	const unsigned char command[12] = {0};
	return (packet(ide, command, NULL, 0) & ERROR_STATUS) == 0;
}

static void change_attention(IDEIFState* ide) {
	require(!ready(ide), "media change did not report unit attention");
	sense(ide, 6, 0x28);
}

static void empty(IDEIFState* ide) {
	require(!ready(ide), "empty drive reported ready");
	sense(ide, 2, 0x3a);
	const unsigned char command[12] = {0x25};
	unsigned char reply[8];
	require((packet(ide, command, reply, sizeof(reply)) & ERROR_STATUS) != 0,
			"empty drive reported usable capacity");
	sense(ide, 2, 0x3a);
}

static uint32_t big_endian(const unsigned char* bytes) {
	return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
		   (uint32_t)bytes[2] << 8 | bytes[3];
}

static void disc(IDEIFState* ide, const char* path) {
	require(ready(ide), "inserted disc is not ready");
	const unsigned char capacity[12] = {0x25};
	unsigned char reply[8];
	require((packet(ide, capacity, reply, sizeof(reply)) & ERROR_STATUS) == 0,
			"inserted disc has no capacity");
	struct stat details;
	require(stat(path, &details) == 0, "cannot inspect reference disc");
	require(big_endian(reply) == (uint32_t)(details.st_size / 2048 - 1) &&
				big_endian(reply + 4) == 2048,
			"capacity does not match inserted disc");
	const unsigned char read_sector[12] = {0x28, 0, 0, 0, 0, 16, 0, 0, 1};
	unsigned char sector[2048];
	require(
		(packet(ide, read_sector, sector, sizeof(sector)) & ERROR_STATUS) == 0,
		"inserted disc cannot be read");
	require(sector[0] == 1 && memcmp(sector + 1, "CD001", 5) == 0,
			"disc sector16 is not the expected ISO9660 descriptor");
}

int main(int argc, char** argv) {
	require(argc == 4, "usage: storage-cdrom-test BIOS VGA_BIOS ISO");
	uint32_t* pixels = calloc((size_t)WIDTH * HEIGHT, sizeof(*pixels));
	require(pixels != NULL, "allocate framebuffer");
	MachineConfig config = {.hardware = {.mem_size = 4 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = WIDTH,
								   .height = HEIGHT,
								   .cpu_gen = 3,
								   .bios = argv[1],
								   .vga_bios = argv[2]}};
	Machine* machine = machine_new(&config, redraw, NULL, pixels);
	require(machine != NULL, "Machine failed with an empty CD-ROM drive");
	IDEIFState* ide = machine_pc(machine)->ide2;
	ide_ioport_write(ide, 6, 0xa0);
	ide_ioport_write(ide, 7, 0xa1);
	require((ide_status_read(ide) & DATA_STATUS) != 0,
			"empty drive did not identify");
	const unsigned identity = ide_data_readw(ide);
	require((identity & 0xdf80U) == 0x8580U,
			"identified device is not a removable ATAPI CD-ROM");
	for (size_t word = 1; word < 256; word++) {
		(void)ide_data_readw(ide);
	}
	empty(ide);
	machine_cdrom(machine, argv[3]);
	change_attention(ide);
	disc(ide, argv[3]);
	machine_cdrom(machine, NULL);
	change_attention(ide);
	empty(ide);
	FILE* released = fopen(argv[3], "r+b");
	require(released != NULL, "ejected disc kept its file lease");
	require(fclose(released) == 0, "close ejected reference disc");
	machine_cdrom(machine, argv[3]);
	change_attention(ide);
	disc(ide, argv[3]);
	machine_cdrom(machine, NULL);
	(void)puts(
		"PASS empty CD-ROM: ATAPI identity, no-medium sense, insert/read, "
		"eject/unlock and reinsert/read.");
	return 0;
}
