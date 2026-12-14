#pragma once

#include "pc.h"
#include "text-screen.h"

void capture_text(PC* pc, const uint32_t* pixels, TextScreen* screen);
void capture_text_sized(PC* pc, const uint32_t* pixels, int canvas_width,
						int canvas_height, TextScreen* screen);
