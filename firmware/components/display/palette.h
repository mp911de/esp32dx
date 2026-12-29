#pragma once

#include <stdbool.h>

#include "esp_err.h"
#include "framebuffer.h"

esp_err_t palette_open(Framebuffer* framebuffer);
bool palette_finish(Framebuffer* framebuffer, unsigned int timeout_ms);
void palette_close(Framebuffer* framebuffer);
