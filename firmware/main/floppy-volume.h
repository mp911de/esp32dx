#pragma once

#include <stdbool.h>
#include <stddef.h>

bool floppy_pack(const char* folder, const char* image, char* error,
				 size_t capacity);
bool floppy_unpack(const char* image, const char* original, const char* stage,
				   char* error, size_t capacity);
bool floppy_copy(const char* source, const char* stage, bool directory,
				 char* error, size_t capacity);
bool floppy_remove(const char* path);
