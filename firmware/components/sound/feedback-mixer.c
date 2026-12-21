#include "feedback-mixer.h"

#include <string.h>

void feedback_start_voice(FeedbackVoice* voices, const uint8_t* pcm,
						  size_t bytes) {
	FeedbackVoice* voice = voices;
	for (size_t i = 1; i < SOUND_VOICES; i++) {
		if (voices[i].left < voice->left) {
			voice = &voices[i];
		}
	}
	*voice = (FeedbackVoice){.next = pcm, .left = bytes / sizeof(int16_t)};
}

static int16_t limit(int32_t sample) {
	if (sample > INT16_MAX) {
		return INT16_MAX;
	}
	return (int16_t)(sample < INT16_MIN ? INT16_MIN : sample);
}

void feedback_mix(FeedbackVoice* voices, int16_t* stereo, size_t frames) {
	for (size_t v = 0; v < SOUND_VOICES; v++) {
		FeedbackVoice* const voice = &voices[v];
		const size_t count = voice->left < frames ? voice->left : frames;
		for (size_t i = 0; i < count; i++) {
			int16_t sample = 0;
			memcpy(&sample, voice->next + i * sizeof(sample), sizeof(sample));
			const int32_t quiet = sample * SOUND_FEEDBACK_PERCENT / 100;
			stereo[i * 2] = limit(stereo[i * 2] + quiet);
			stereo[i * 2 + 1] = limit(stereo[i * 2 + 1] + quiet);
		}
		if (count != 0) {
			voice->next += count * sizeof(int16_t);
			voice->left -= count;
		}
	}
}
