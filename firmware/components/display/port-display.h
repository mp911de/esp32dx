#pragma once

#include <stddef.h>
#include <stdint.h>

#include "board-display.h"
#include "esp_err.h"
#include "framebuffer.h"
#include "panel-selection.h"

enum { DISPLAY_PORT_FRAMES = 2 };

#define DISPLAY_PORT_HDMI_PIXELS \
	((size_t)DISPLAY_HDMI_WIDTH * DISPLAY_HDMI_HEIGHT * DISPLAY_PORT_FRAMES)
#define DISPLAY_PORT_PSRAM_BYTES                                \
	(sizeof(uint16_t) *                                         \
	 (DISPLAY_PANEL_MAX_FRAME_PIXELS > DISPLAY_PORT_HDMI_PIXELS \
		  ? DISPLAY_PANEL_MAX_FRAME_PIXELS                      \
		  : DISPLAY_PORT_HDMI_PIXELS))

typedef struct {
	bool on;
	char message[160];
} DisplayStatus;

typedef void DisplayVolume(unsigned int level);
typedef bool DisplayAnimation(Framebuffer* framebuffer);

bool display_port_start(Framebuffer* framebuffer);
void display_port_animate(DisplayAnimation* animate);
const DisplayStatus* display_port_status(void);
void display_port_brightness(unsigned int level);
void display_port_volume(unsigned int level, bool muted,
						 DisplayVolume* changed);
