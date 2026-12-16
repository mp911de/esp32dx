#ifndef ESP386DX_LEVELS_H
#define ESP386DX_LEVELS_H

#include <stdbool.h>

#include "input.h"

enum {
	LEVELS_MAX = 16,
	LEVELS_BRIGHTNESS_START = 11,
	LEVELS_VOLUME_START = 12
};

typedef struct {
	unsigned brightness;
	unsigned volume;
	bool muted;
} Levels;

extern const Levels levels_start;

void levels_press(Levels* levels, InputMediaKey key);

#endif
