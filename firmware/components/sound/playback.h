#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "pcm.h"

enum {
	SOUND_BLOCK = 128,
	SOUND_CAPACITY = 6144,
	SOUND_TARGET = 2560,
	SOUND_FADE = 64,
	SOUND_FINISH_BLOCKS = 2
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
} PlaybackCounters;

typedef struct {
	int16_t frames[SOUND_CAPACITY][2];
	size_t head;
	size_t count;
	size_t unfinished;
	size_t abandoned;
	int32_t level;
	uint32_t fraction;
	unsigned fade;
	int16_t last[2];
	int16_t origin[2];
	bool playing;
	PlaybackCounters counters;
} Playback;

void playback_enqueue(Playback* sound, const int16_t* stereo, size_t frames);
bool playback_take_unfinished(Playback* sound, int16_t* stereo, size_t frames);
void playback_finish(Playback* sound, const int16_t* stereo, size_t frames);
void playback_render(Playback* sound, int16_t* stereo, size_t frames);
void playback_downmix_mono(int16_t* stereo, size_t frames);
bool playback_is_silent(const int16_t* stereo, size_t frames);
