#include "feedback.h"

#include <stdatomic.h>
#include <stdio.h>

#include "esp_attr.h"
#include "esp_log.h"
#include "feedback-mixer.h"
#include "port-sound.h"

static const char* const tag = "sound";
static atomic_uint feedback_request;

EXT_RAM_BSS_ATTR static uint8_t brightness_pcm[12288];
EXT_RAM_BSS_ATTR static uint8_t volume_pcm[20480];
static size_t brightness_pcm_length;
static size_t volume_pcm_length;

static size_t load_sample(const char* path, uint8_t* pcm, size_t capacity) {
	FILE* file = fopen(path, "rb");
	if (file == NULL) {
		ESP_LOGW(tag, "Missing %s", path);
		return 0;
	}
	size_t size = fread(pcm, 1, capacity, file);
	if ((size == capacity && fgetc(file) != EOF) || ferror(file) ||
		size % 2 != 0 || size == 0) {
		ESP_LOGW(tag, "Invalid %s", path);
		size = 0;
	}
	(void)fclose(file);
	return size;
}

void feedback_load(void) {
	brightness_pcm_length = load_sample("/resources/brightness.pcm",
										brightness_pcm, sizeof(brightness_pcm));
	volume_pcm_length =
		load_sample("/resources/volume.pcm", volume_pcm, sizeof(volume_pcm));
}

void sound_request_feedback(SoundFeedback feedback) {
	atomic_fetch_or(&feedback_request, 1U << feedback);
}

void feedback_render(int16_t* stereo, size_t frames) {
	static FeedbackVoice voices[SOUND_VOICES];
	const unsigned wanted = atomic_exchange(&feedback_request, 0);
	if ((wanted & (1U << SOUND_FEEDBACK_BRIGHTNESS)) != 0) {
		feedback_start_voice(voices, brightness_pcm, brightness_pcm_length);
	}
	if ((wanted & (1U << SOUND_FEEDBACK_VOLUME)) != 0) {
		feedback_start_voice(voices, volume_pcm, volume_pcm_length);
	}
	feedback_mix(voices, stereo, frames);
}
