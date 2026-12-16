#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef SOUND_FULL_VOLUME_DB
#define SOUND_FULL_VOLUME_DB (-7.5)
#endif

#ifndef SOUND_FEEDBACK_PERCENT
#define SOUND_FEEDBACK_PERCENT 32
#endif

enum {
	SOUND_RATE = 44100,
	SOUND_BLOCK = 128,
	SOUND_CAPACITY = 6144,
	SOUND_TARGET = 2560,
	SOUND_FADE = 64,
	SOUND_LEVELS = 16,
	SOUND_LEVEL_START = 8,
	SOUND_VOICES = 4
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
	int32_t level;
	uint32_t fraction;
	unsigned fade;
	int16_t last[2];
	int16_t origin[2];
	bool playing;
	SoundCounters counters;
} Sound;

typedef struct {
	const uint8_t* next;
	size_t left;
} SoundVoice;

void sound_write(Sound* sound, const int16_t* stereo, size_t frames);
void sound_read(Sound* sound, int16_t* stereo, size_t frames);
void sound_mono(int16_t* stereo, size_t frames);
uint8_t sound_gain(unsigned level);
bool sound_silent(const int16_t* stereo, size_t frames);
void sound_play(SoundVoice* voices, const uint8_t* pcm, size_t bytes);
void sound_mix(SoundVoice* voices, int16_t* stereo, size_t frames);
