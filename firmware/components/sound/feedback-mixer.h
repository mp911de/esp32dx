#pragma once

#include <stddef.h>
#include <stdint.h>

#ifndef SOUND_FEEDBACK_PERCENT
#define SOUND_FEEDBACK_PERCENT 32
#endif

enum { SOUND_VOICES = 4 };

typedef struct {
	const uint8_t* next;
	size_t left;
} FeedbackVoice;

void feedback_start_voice(FeedbackVoice* voices, const uint8_t* pcm,
						  size_t bytes);
void feedback_mix(FeedbackVoice* voices, int16_t* stereo, size_t frames);
