#pragma once

#include <stddef.h>
#include <stdint.h>

#include "board-display.h"
#include "display.h"
#include "esp_err.h"

enum { DISPLAY_PORT_FRAMES = 2, DISPLAY_LARGEST_PIXELS = 1200 * 1920 };
_Static_assert(DISPLAY_LARGEST_PIXELS >=
				   DISPLAY_HDMI_WIDTH * DISPLAY_HDMI_HEIGHT,
			   "the 10.1 inch panel has the largest picture");

#define DISPLAY_PORT_PSRAM_BYTES \
	(sizeof(uint16_t) * DISPLAY_LARGEST_PIXELS * DISPLAY_PORT_FRAMES)
#define DISPLAY_PORT_BLOCK_BYTES (1280U * 6U * 2U)
#define DISPLAY_PORT_STRIP_BYTES (16U * 480U * 2U)
#define DISPLAY_PORT_REPEAT_BYTES 512U
#define DISPLAY_PORT_INTERNAL_BYTES                             \
	(2U * DISPLAY_PORT_BLOCK_BYTES + DISPLAY_PORT_STRIP_BYTES + \
	 DISPLAY_PORT_REPEAT_BYTES + 2048U)

typedef struct {
	bool on;
	char message[160];
} DisplayStatus;

typedef struct {
	uint8_t address;
	DisplaySize size;
} DisplayTouch;

typedef bool DisplayAnimation(Framebuffer* framebuffer);

bool display_port_start(Framebuffer* framebuffer);
void display_port_animate(DisplayAnimation* animate);
const DisplayStatus* display_port_status(void);
void display_show_eject(void);
DisplayTouch display_port_touch(void);
uint8_t display_port_text_rows(void);
bool display_touch_placement(DisplayPlacement* placement);
void display_show_brightness(void);
void display_show_volume(void);
