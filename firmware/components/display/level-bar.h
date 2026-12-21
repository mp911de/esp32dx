#pragma once

#include "display.h"

enum { LEVEL_BAR_BLOCKS = 16 };

typedef enum {
	LEVEL_BAR_HIDDEN,
	LEVEL_BAR_BRIGHTNESS,
	LEVEL_BAR_VOLUME
} LevelBarKind;

typedef struct {
	LevelBarKind kind;
	unsigned int level;
	bool muted;
} LevelBar;

typedef struct {
	size_t first;
	size_t count;
} LevelBarSpan;

DisplayRect level_bar_place(DisplaySize output, DisplayRotation rotation);
LevelBarSpan level_bar_draw(const LevelBar* bar, uint16_t* frame,
							DisplaySize output, DisplayRotation rotation);
