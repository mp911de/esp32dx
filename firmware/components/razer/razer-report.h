#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { RAZER_REPORT = 90, RAZER_LEDS = 11, RAZER_PERIOD_MS = 50 };

typedef struct {
	uint8_t red;
	uint8_t green;
	uint8_t blue;
} RazerColour;

void razer_frame_report(uint8_t report[RAZER_REPORT],
						const RazerColour leds[RAZER_LEDS]);
void razer_effect_report(uint8_t report[RAZER_REPORT]);
bool razer_accepted(const uint8_t* reply, size_t size);
