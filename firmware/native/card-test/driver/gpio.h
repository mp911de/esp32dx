#pragma once

#include <stdint.h>

#include "esp_err.h"

enum { GPIO_MODE_INPUT, GPIO_MODE_OUTPUT };

typedef struct {
	uint64_t pin_bit_mask;
	int mode;
} gpio_config_t;

int gpio_get_level(int pin);
esp_err_t gpio_set_level(int pin, uint32_t level);
esp_err_t gpio_config(const gpio_config_t* config);
