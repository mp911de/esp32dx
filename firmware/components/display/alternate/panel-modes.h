#pragma once

#include <stddef.h>

#include "display.h"

#define DISPLAY_PANEL_MAX_FRAME_PIXELS (1200u * 1920u)

typedef struct {
	const char* name;
	unsigned width, height;
	unsigned hfp, hsync, hbp;
	unsigned vfp, vsync, vbp;
	unsigned clock_hz, lanes, lane_mbps, frames;
	DisplayRotation rotation;
} DisplayMode;

typedef struct {
	DisplayMode mode;
	uint8_t touch;
} DisplayPanel;

static inline uint32_t display_mode_millihertz(const DisplayMode* mode) {
	uint64_t columns = mode->width + mode->hfp + mode->hsync + mode->hbp;
	uint64_t rows = mode->height + mode->vfp + mode->vsync + mode->vbp;
	uint64_t pixels = columns * rows;
	return pixels ? mode->clock_hz * 1000ULL / pixels : 0;
}

static inline uint32_t display_mode_lane_need_mbps(const DisplayMode* mode) {
	uint64_t divisor = mode->lanes * 1000000ULL;
	return divisor ? (mode->clock_hz * 24ULL + divisor - 1) / divisor : 0;
}
