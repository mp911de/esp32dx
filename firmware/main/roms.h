#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "esp_partition.h"
#include "problem.h"

typedef struct {
	const void* data;
	size_t length;
	esp_partition_mmap_handle_t mapping;
} RomImage;

bool roms_start(Problem* problem);
bool roms_mt32(RomImage* image, Problem* problem);
