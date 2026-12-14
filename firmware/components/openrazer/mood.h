#pragma once

#include <stdint.h>

#include "framebuffer.h"

enum { PICTURE_MOOD_CHANNELS = 3 };

void picture_mood(const FramebufferView* view,
				  uint8_t rgb[PICTURE_MOOD_CHANNELS]);
