#include <errno.h>
#include <limits.h>
#include <stdint.h>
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

enum {
	ROM_BLOCK = 512,
	ROM_SEGMENT = 0x10000,
	ROM_BLOCKS = 2,
	ROM_ENTRY = 3,
	ROM_JUMP = 0xE9,
	STUB_CALL = 2
};

extern const uint8_t stub_start[] __asm__("_binary_rom_banner_bin_start");
extern const uint8_t stub_end[] __asm__("_binary_rom_banner_bin_end");

static uint16_t banner[MACHINE_BANNER_CELLS];
static size_t banner_count;

void machine_rom_banner(const uint16_t* cells, size_t count) {
	banner_count = count < MACHINE_BANNER_CELLS ? count : MACHINE_BANNER_CELLS;
	memcpy(banner, cells, banner_count * sizeof(banner[0]));
}

static void put16(uint8_t* at, size_t value) {
	at[0] = (uint8_t)value;
	at[1] = (uint8_t)(value >> 8);
}

static size_t with_banner(uint8_t* rom, size_t length, size_t room) {
	const size_t stub = (size_t)((uintptr_t)stub_end - (uintptr_t)stub_start);
	const size_t body = length + stub + (banner_count + 1) * sizeof(banner[0]);
	const size_t whole = (body / ROM_BLOCK + 1) * ROM_BLOCK;
	if (banner_count == 0 || length <= ROM_ENTRY + 2 || whole > room ||
		whole > ROM_SEGMENT || rom[0] != 0x55 || rom[1] != 0xAA ||
		rom[ROM_ENTRY] != ROM_JUMP) {
		return length;
	}
	uint8_t* added = rom + length;
	memset(added, 0, whole - length);
	memcpy(added, stub_start, stub);
	const size_t init =
		ROM_ENTRY + 3 + rom[ROM_ENTRY + 1] + ((size_t)rom[ROM_ENTRY + 2] << 8);
	put16(added + STUB_CALL, init - (length + STUB_CALL + 2));
	put16(rom + ROM_ENTRY + 1, length - (ROM_ENTRY + 3));
	for (size_t i = 0; i < banner_count; i++) {
		put16(added + stub + i * sizeof(banner[0]), banner[i]);
	}
	rom[ROM_BLOCKS] = (uint8_t)(whole / ROM_BLOCK);
	uint8_t sum = 0;
	for (size_t i = 0; i < whole; i++) {
		sum = (uint8_t)(sum + rom[i]);
	}
	rom[whole - 1] = (uint8_t)-sum;
	return whole;
}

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
		if (!backward && strcmp(file, ":vgabios") == 0) {
			length = with_banner(output, length, 0x100000UL - addr);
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
