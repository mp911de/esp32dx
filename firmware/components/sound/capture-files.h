#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

enum {
	CAPTURE_FILES = 10,
	CAPTURE_SECONDS = 10,
	CAPTURE_FRAME_BYTES = 2 * sizeof(int16_t),
	CAPTURE_PATH = 512,
};

typedef struct {
	char folder[CAPTURE_PATH - 32];
	unsigned next;
	FILE* file;
	uint32_t frames;
} CaptureFiles;

bool capture_files_start(CaptureFiles* files, const char* root);
bool capture_files_write(CaptureFiles* files, const int16_t* stereo,
						 size_t frames);
bool capture_files_stop(CaptureFiles* files);
