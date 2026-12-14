#pragma once

#include <stddef.h>

size_t cp437_to_utf8(const char* row, size_t length, char* out,
					 size_t capacity);
