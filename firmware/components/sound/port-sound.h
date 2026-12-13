#pragma once

#include "esp_err.h"
#include "sound.h"

esp_err_t sound_port_start(void);
void sound_port_submit(const int16_t* stereo, size_t frames,
					   uint64_t shortfall);
esp_err_t sound_port_volume(unsigned percent);
