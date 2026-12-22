#pragma once

#include "display.h"
#include "port-display.h"

typedef struct {
	const char* name;
	DisplaySize size;
	DisplayRotation rotation;
	unsigned int frame_count;
	size_t frame_bytes;
	uint32_t frame_us;
	uint16_t* frames[DISPLAY_PORT_FRAMES];
	uint8_t touch_address;
	bool has_backlight;
} DisplayOutput;

esp_err_t display_output_open(DisplayOutput* screen);
esp_err_t display_output_start(void);
bool display_output_scanning(void);
void display_output_await_frame(void);
void display_output_wait_frame(unsigned int timeout_ms);
esp_err_t display_output_present(uint16_t* frame);
esp_err_t display_output_set_brightness(unsigned int level);
bool display_output_close(void);
