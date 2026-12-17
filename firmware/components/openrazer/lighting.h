#pragma once

#include "razer-report.h"

void razer_render_frame(RazerColour leds[RAZER_LEDS]);
void razer_initial_response(const uint8_t* reply, size_t size);
void razer_usb_start(void);
