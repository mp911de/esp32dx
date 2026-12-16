#pragma once

#include "esp_err.h"
#include "sound.h"

typedef enum { SOUND_FEEDBACK_BRIGHTNESS, SOUND_FEEDBACK_VOLUME } SoundFeedback;

esp_err_t sound_port_start(void);
void sound_port_volume(unsigned level);
void sound_port_feedback(SoundFeedback feedback);
void sound_port_submit(const int16_t* stereo, size_t frames);
