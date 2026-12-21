#pragma once

#include "esp_codec_dev.h"
#include "esp_err.h"

esp_err_t i2s_output_start(void);
const audio_codec_data_if_t* i2s_output_interface(void);
void i2s_output_close(void);
