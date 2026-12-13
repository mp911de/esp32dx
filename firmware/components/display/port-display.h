#pragma once

#include <stddef.h>
#include <stdint.h>

#include "board-display.h"
#include "esp_err.h"
#include "panel-modes.h"
#include "picture.h"

enum { DISPLAY_PORT_FRAMES = 2 };

#define DISPLAY_PORT_HDMI_PIXELS \
	((size_t)DISPLAY_HDMI_WIDTH * DISPLAY_HDMI_HEIGHT)
#define DISPLAY_PORT_PANEL_PIXELS \
	((size_t)DISPLAY_PANEL_MAX_FRAME_PIXELS / DISPLAY_PORT_FRAMES)
#define DISPLAY_PORT_PSRAM_BYTES                           \
	((size_t)DISPLAY_PORT_FRAMES * sizeof(uint16_t) *      \
	 (DISPLAY_PORT_PANEL_PIXELS > DISPLAY_PORT_HDMI_PIXELS \
		  ? DISPLAY_PORT_PANEL_PIXELS                      \
		  : DISPLAY_PORT_HDMI_PIXELS))

esp_err_t display_port_start(Picture* picture);
const char* display_port_name(void);
DisplaySize display_port_size(void);
size_t display_port_health(char* text, size_t capacity);
size_t display_port_registers(char* text, size_t capacity, unsigned int line);
