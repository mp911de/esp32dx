#pragma once

#include <stddef.h>
#include <stdint.h>

#include "display.h"

enum {
	DISPLAY_PANEL_COUNT = 3,
	DISPLAY_PANEL_MAX_WIDTH = 1200,
	DISPLAY_PANEL_MAX_HEIGHT = 1920,
	DISPLAY_PANEL_MAX_FRAME_PIXELS =
		DISPLAY_PANEL_MAX_WIDTH * DISPLAY_PANEL_MAX_HEIGHT,
	DISPLAY_PANEL_TOUCH_GT911 = 0x5d,
	DISPLAY_PANEL_TOUCH_ILI79600A = 0x41
};

typedef struct {
	const char* name;
	unsigned int width;
	unsigned int height;
	unsigned int hfp;
	unsigned int hsync;
	unsigned int hbp;
	unsigned int vfp;
	unsigned int vsync;
	unsigned int vbp;
	uint32_t clock_hz;
	unsigned int lanes;
	unsigned int lane_mbps;
	unsigned int frames;
	DisplayRotation rotation;
} DisplayMode;

typedef struct {
	DisplayMode mode;
	uint8_t touch;
	const uint8_t (*pairs)[2];
	size_t pair_count;
	const uint8_t* stream;
	size_t stream_bytes;
	bool soft_reset;
} DisplayPanel;

extern const DisplayPanel display_panels[DISPLAY_PANEL_COUNT];

uint32_t display_mode_millihertz(const DisplayMode* mode);
uint32_t display_mode_lane_need_mbps(const DisplayMode* mode);
