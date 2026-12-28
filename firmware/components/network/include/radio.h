#pragma once

#include "esp_err.h"

esp_err_t radio_start(void);
void radio_wifi_settled(void);
const char* radio_chip(void);
