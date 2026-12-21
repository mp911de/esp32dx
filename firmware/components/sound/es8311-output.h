#pragma once

#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"

esp_err_t es8311_output_start(void);
void es8311_output_close(void);
esp_err_t es8311_output_write(int16_t* stereo, size_t frames);
