#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	SOUND_RATE = 44100,
	SOUND_BLOCK = 128,
	SOUND_CAPACITY = 1024,
	SOUND_TARGET = 512,
	SOUND_FADE = 64,
	SOUND_LEVELS = 16,
	SOUND_LEVEL_START = 12
};

typedef struct {
	uint64_t written;
	uint64_t consumed;
	uint64_t dropped;
	uint64_t silence;
	uint64_t underruns;
	uint64_t overruns;
	uint64_t output;
	size_t peak;
} SoundCounters;

typedef struct {
	int16_t frames[SOUND_CAPACITY][2];
	size_t head;
	size_t count;
	uint32_t fraction;
	unsigned fade;
	int16_t last[2];
	int16_t origin[2];
	bool playing;
	SoundCounters counters;
} Sound;

void sound_write(Sound* sound, const int16_t* stereo, size_t frames);
void sound_read(Sound* sound, int16_t* stereo, size_t frames);
void sound_mono(int16_t* stereo, size_t frames);
uint8_t sound_gain(unsigned level);
