#pragma once

#include "display.h"

enum { CONTROL_BLOCKS = 16 };

typedef enum {
	CONTROL_HIDDEN,
	CONTROL_BRIGHTNESS,
	CONTROL_VOLUME,
	CONTROL_EJECT
} ControlKind;

typedef struct {
	ControlKind kind;
	unsigned int level;
	bool muted;
} ControlsOverlay;

typedef struct {
	size_t first;
	size_t count;
} OverlaySpan;

DisplayRect controls_overlay_place(ControlKind kind, DisplaySize output,
								   DisplayRotation rotation);
OverlaySpan controls_overlay_draw(const ControlsOverlay* bar, uint16_t* frame,
								  DisplaySize output, DisplayRotation rotation);
