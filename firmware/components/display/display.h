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
	unsigned int scale_x;
	unsigned int scale_y;
	unsigned int nns_x;
	unsigned int nns_y;
	unsigned int x;
	unsigned int y;
	unsigned int width;
	unsigned int height;
} DisplayPlacement;

typedef struct {
	unsigned int x;
	unsigned int y;
	unsigned int width;
	unsigned int height;
} DisplayRect;

typedef struct {
	DisplayRect picture;
	unsigned int x;
	unsigned int y;
} DisplayPart;

typedef enum { DISPLAY_KEEP, DISPLAY_BLACK, DISPLAY_RENDER } DisplayStep;

enum { DISPLAY_LEVELS = 16 };

uint8_t display_backlight_percent(unsigned int level);
size_t display_pixel(DisplaySize output, DisplayRotation rotation,
					 unsigned int x, unsigned int y);
bool display_point(const DisplayPlacement* placement, unsigned int x,
				   unsigned int y, uint16_t* across, uint16_t* down);
DisplayStep display_step(const FramebufferView* view, uint32_t shown,
						 DisplaySize output, DisplayRotation rotation,
						 DisplayPlacement* placement);
const char* display_path(DisplayStep step, const FramebufferView* view,
						 const DisplayPlacement* placement);
bool display_place(DisplaySize picture, DisplaySize output,
				   DisplayRotation rotation, DisplayPlacement* placement);
bool display_part(const DisplayPlacement* placement,
				  const DisplayRect* uncovered, DisplayPart* part);
bool display_keeps_edges(const FramebufferView* view,
						 const DisplayPlacement* placement);
void display_enlarge(const DisplayPlacement* placement, const DisplayPart* part,
					 const uint16_t* picture, size_t stride, uint16_t* frame);
bool display_clear_bars_rgb565(const DisplayPlacement* placement,
							   uint16_t* destination,
							   size_t destination_stride);
bool display_blit_rgb565(const DisplayPlacement* placement,
						 const uint16_t* source, size_t source_stride,
						 uint16_t* destination, size_t destination_stride);
