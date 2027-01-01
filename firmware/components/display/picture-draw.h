#pragma once

#include "esp_err.h"
#include "framebuffer.h"

esp_err_t picture_draw_open(Framebuffer* framebuffer);
void picture_draw_close(Framebuffer* framebuffer);
