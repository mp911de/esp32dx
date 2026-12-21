#pragma once

#include <stddef.h>
#include <stdint.h>

#include "board-display.h"
#include "display.h"
#include "esp_err.h"

enum { DISPLAY_PORT_FRAMES = 2 };

#define DISPLAY_PORT_PSRAM_BYTES                                   \
	(sizeof(uint16_t) * DISPLAY_HDMI_WIDTH * DISPLAY_HDMI_HEIGHT * \
	 DISPLAY_PORT_FRAMES)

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
bool display_touch_placement(DisplayPlacement* placement);
void display_set_brightness(unsigned int level);
void display_show_volume(unsigned int level, bool muted);
