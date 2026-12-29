#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pcm.h"
#include "task-stacks.h"

enum {
	CAPTURE_PENDING_BYTES = 24000 * PCM_FRAME_BYTES,
	CAPTURE_CHUNK_BYTES = 8192,
};

#define CAPTURE_PSRAM_BYTES(header)                                     \
	(CAPTURE_PENDING_BYTES + 1U + CAPTURE_CHUNK_BYTES + STACK_CAPTURE + \
	 3U * (header))

void sound_capture(const char* root, bool on);
void sound_capture_write(const int16_t* stereo, size_t frames);
