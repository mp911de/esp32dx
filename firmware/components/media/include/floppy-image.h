#pragma once

#include <stdbool.h>

typedef struct {
	char text[160];
} FloppyDetail;

const char* floppy_pack(const char* folder, const char* image,
						FloppyDetail* detail);
const char* floppy_unpack(const char* image, const char* original,
						  const char* stage, FloppyDetail* detail);
const char* floppy_copy(const char* source, const char* stage, bool directory,
						FloppyDetail* detail);
