#ifndef ESP386DX_LEVELS_H
#define ESP386DX_LEVELS_H

#include <stdbool.h>

#include "input.h"

enum { LEVELS_MAX = 16 };

typedef struct {
	unsigned brightness;
	unsigned volume;
	bool muted;
} Levels;

void levels_press(Levels* levels, InputMediaKey key);

#endif
