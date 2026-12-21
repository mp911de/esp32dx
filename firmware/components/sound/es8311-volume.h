#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifndef SOUND_FULL_VOLUME_DB
#define SOUND_FULL_VOLUME_DB (-7.5)
#endif

enum { SOUND_LEVELS = 16 };

typedef struct {
	unsigned requested;
	unsigned retry_blocks;
} Es8311Volume;

uint8_t es8311_volume_register(unsigned level);
bool es8311_apply_volume(Es8311Volume* volume, unsigned level,
						 bool (*write_gain)(uint8_t));
