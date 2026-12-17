#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"
#include "storage-io.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

#include "allocation.h"

static const void* bios_data;
static size_t bios_length;
static const void* vga_data;
static size_t vga_length;

static bool (*read_image)(const char*, void*, size_t);

void machine_rom_reader(bool (*read_rom)(const char* file, void* destination,
										 size_t length),
						size_t bios_size, size_t vga_size) {
	read_image = read_rom;
	bios_length = bios_size;
	vga_length = vga_size;
}

void machine_roms(const void* bios, size_t bios_size, const void* vga,
				  size_t vga_size) {
	read_image = NULL;
	bios_data = bios;
	bios_length = bios_size;
	vga_data = vga;
	vga_length = vga_size;
}

static _Noreturn void fail(const char* what, int error) {
	if (error) {
		errno = error;
	}
	perror(what);
	machine_core_abort();
}

void* bigmalloc(size_t size) {
	void* memory = machine_calloc(1, size);
	if (size == 0 && memory == NULL) {
		fail("calloc", 0);
	}
	return memory;
}

int load_rom(void* phys_mem, const char* file, uword addr, int backward) {
	const void* data = NULL;
	size_t length = 0;
	if (strcmp(file, ":bios") == 0) {
		data = bios_data;
		length = bios_length;
	} else if (strcmp(file, ":vgabios") == 0) {
		data = vga_data;
		length = vga_length;
	}
	if (file[0] == ':') {
		if ((read_image == NULL && data == NULL) || length == 0 ||
			length > INT_MAX || addr > 0x100000UL ||
			(backward ? length > addr : length > 0x100000UL - addr)) {
			fail(file, EINVAL);
		}
		void* output =
			(unsigned char*)phys_mem + addr - (backward ? length : 0);
		if (read_image != NULL) {
			if (!read_image(file, output, length)) {
				fail(file, EIO);
			}
		} else {
			memcpy(output, data, length);
		}
		return (int)length;
	}
	FILE* rom = fopen(file, "rb");
	if (rom == NULL || fseek(rom, 0, SEEK_END) != 0) {
		fail(file, 0);
	}
	long size = ftell(rom);
	if (size <= 0 || size > INT_MAX ||
		(backward ? (unsigned long)size > addr
				  : (unsigned long)size > 0x100000UL - addr)) {
		fail(file, EFBIG);
	}
	if (fseek(rom, 0, SEEK_SET) != 0) {
		fail(file, 0);
	}
	unsigned char* destination = (unsigned char*)phys_mem + addr;
	if (backward) {
		destination -= size;
	}
	if (fread(destination, 1, (size_t)size, rom) != (size_t)size) {
		fail(file, EIO);
	}
	if (fclose(rom) != 0) {
		fail(file, 0);
	}
	return (int)size;
}
