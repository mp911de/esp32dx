#pragma once

#include <stddef.h>

enum { SERVICE_JPEG_HEADER_BYTES = 4096, SERVICE_JPEG_FIRST_DIVISOR = 8 };

size_t service_jpeg_payload_limit(size_t raw, size_t room);
size_t service_jpeg_first_capacity(size_t raw, size_t last);
size_t service_jpeg_next_capacity(size_t raw, size_t capacity);
