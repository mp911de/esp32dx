#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "framebuffer.h"

typedef struct {
	unsigned int width;
	unsigned int height;
} DisplaySize;

typedef enum {
	DISPLAY_ROTATION_0 = 0,
	DISPLAY_ROTATION_90 = 90,
	DISPLAY_ROTATION_270 = 270
} DisplayRotation;

typedef struct {
	DisplaySize picture;
	DisplaySize output;
	DisplayRotation rotation;
	unsigned int sixteenths;
	unsigned int x;
	unsigned int y;
	unsigned int width;
	unsigned int height;
} DisplayPlacement;

typedef enum { DISPLAY_KEEP, DISPLAY_BLACK, DISPLAY_RENDER } DisplayStep;

enum { DISPLAY_LEVELS = 16, DISPLAY_LEVEL_START = 11 };

uint8_t display_backlight_duty(unsigned int level);
uint16_t display_rgb565(uint32_t pixel);
size_t display_pixel(DisplaySize output, DisplayRotation rotation,
					 unsigned int x, unsigned int y);
DisplayStep display_step(const FramebufferView* view, uint32_t shown,
						 DisplaySize output, DisplayRotation rotation,
						 DisplayPlacement* placement);
const char* display_path(DisplayStep step);
bool display_place(DisplaySize picture, DisplaySize output,
				   DisplayRotation rotation, DisplayPlacement* placement);
bool display_clear_bars_rgb565(const DisplayPlacement* placement,
							   uint16_t* destination,
							   size_t destination_stride);
bool display_blit_rgb565(const DisplayPlacement* placement,
						 const uint32_t* source, size_t source_stride,
						 uint16_t* destination, size_t destination_stride);
