#pragma once

#include <stdint.h>

#include "picture.h"

enum { PICTURE_MOOD_CHANNELS = 3 };

void picture_mood(const PictureView* view, uint8_t rgb[PICTURE_MOOD_CHANNELS]);
