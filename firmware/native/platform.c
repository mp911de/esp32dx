#include "platform.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>

#include "pc.h"

void* bigmalloc(size_t size) {
	void* memory = calloc(1, size);
	if (memory == NULL) {
		perror("calloc");
		exit(2);
	}
	return memory;
}

int load_rom(void* phys_mem, const char* path, uword address, int backward) {
	FILE* file = fopen(path, "rb");
	if (file == NULL) {
		perror(path);
		exit(2);
	}
	if (fseek(file, 0, SEEK_END) != 0) {
		perror(path);
		exit(2);
	}
	long size = ftell(file);
	if (size <= 0 || size > INT_MAX ||
		(backward ? (unsigned long)size > address
				  : (unsigned long)size > 0x100000UL - address)) {
		fprintf(stderr, "Invalid ROM size: %s\n", path);
		exit(2);
	}
	rewind(file);
	unsigned char* destination = (unsigned char*)phys_mem + address;
	if (backward) {
		destination -= size;
	}
	if (fread(destination, 1, (size_t)size, file) != (size_t)size) {
		fprintf(stderr, "Cannot read ROM: %s\n", path);
		exit(2);
	}
	if (fclose(file) != 0) {
		perror(path);
		exit(2);
	}
	return (int)size;
}
