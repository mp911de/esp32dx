#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

typedef enum { SOUND_FEEDBACK_BRIGHTNESS, SOUND_FEEDBACK_VOLUME } SoundFeedback;

typedef void SoundFinish(int16_t* stereo, size_t frames);

esp_err_t sound_port_start(SoundFinish* finish);
void sound_request_feedback(SoundFeedback feedback);
void sound_queue_audio(const int16_t* stereo, size_t frames);
