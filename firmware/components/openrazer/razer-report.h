#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { RAZER_REPORT_SIZE = 90, RAZER_LEDS = 11, RAZER_PERIOD_MS = 50 };

typedef struct {
	uint8_t red;
	uint8_t green;
	uint8_t blue;
} RazerColour;

void razer_set_custom_frame_report(uint8_t report[RAZER_REPORT_SIZE],
								   const RazerColour leds[RAZER_LEDS]);
void razer_enable_custom_frame_report(uint8_t report[RAZER_REPORT_SIZE]);
bool razer_response_accepted(const uint8_t* response, size_t size);
