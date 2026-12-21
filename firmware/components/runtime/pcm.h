#pragma once

#include <stdint.h>

enum {
	PCM_RATE = 44100,
	PCM_CHANNELS = 2,
	PCM_FRAME_BYTES = PCM_CHANNELS * sizeof(int16_t)
};
