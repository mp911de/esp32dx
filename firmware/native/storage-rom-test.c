#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

enum { MEMORY = 1048576, VGA_ADDRESS = 0xC0000 };

typedef struct {
	unsigned char* memory;
	size_t bios_size;
	size_t vga_size;
	bool loaded;
} Load;

static void load(void* context) {
	Load* image = context;
	image->loaded = load_rom(image->memory, ":bios", MEMORY, 1) == (int)image->bios_size &&
		load_rom(image->memory, ":vgabios", VGA_ADDRESS, 0) == (int)image->vga_size;
}

static unsigned char* read_image(const char* path, size_t* length) {
	FILE* file = fopen(path, "rb");
	if (file == NULL || fseek(file, 0, SEEK_END) != 0) {
		exit(1);
	}
	const long size = ftell(file);
	if (size <= 0 || size > MEMORY || fseek(file, 0, SEEK_SET) != 0) {
		exit(1);
	}
	unsigned char* bytes = malloc((size_t)size);
	if (bytes == NULL || fread(bytes, 1, (size_t)size, file) != (size_t)size ||
		fclose(file) != 0) {
		exit(1);
	}
	*length = (size_t)size;
	return bytes;
}

int main(int argc, char** argv) {
	if (argc != 3) {
		return 2;
	}
	size_t bios_size = 0;
	size_t vga_size = 0;
	unsigned char* bios = read_image(argv[1], &bios_size);
	unsigned char* vga = read_image(argv[2], &vga_size);
	unsigned char* memory = malloc(MEMORY);
	if (memory == NULL || bios_size >= MEMORY - VGA_ADDRESS ||
		vga_size >= MEMORY - VGA_ADDRESS - bios_size) {
		return 1;
	}
	memset(memory, 0x5A, MEMORY);
	machine_roms(bios, bios_size, vga, vga_size);
	Load image = {.memory = memory, .bios_size = bios_size, .vga_size = vga_size};
	if (machine_guard(load, &image) != 0 || !image.loaded ||
		memcmp(memory + MEMORY - bios_size, bios, bios_size) != 0 ||
		memcmp(memory + VGA_ADDRESS, vga, vga_size) != 0) {
		return 1;
	}
	for (size_t i = 0; i < MEMORY; i++) {
		if ((i < VGA_ADDRESS || i >= VGA_ADDRESS + vga_size) &&
			i < MEMORY - bios_size && memory[i] != 0x5A) {
			return 1;
		}
	}
	free(memory);
	free(vga);
	free(bios);
	puts("storage-rom-test passed: source-built ROM bytes and address boundaries match");
	return 0;
}
