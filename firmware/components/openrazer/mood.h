#pragma once

#include <stdint.h>

#include "framebuffer.h"

enum { PICTURE_MOOD_CHANNELS = 3 };

typedef struct {
	uint8_t ring[PICTURE_MOOD_CHANNELS];
	uint8_t wheel[PICTURE_MOOD_CHANNELS];
	uint8_t logo[PICTURE_MOOD_CHANNELS];
} PictureMood;

void picture_mood(const FramebufferView* view, PictureMood* mood);
