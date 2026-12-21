#pragma once

#include "esp_err.h"
#include "input.h"
#include "port-display.h"

esp_err_t touch_port_start(DisplayTouch display, InputSink sink);
