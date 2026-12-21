#pragma once

#include <stddef.h>
#include <stdint.h>

void feedback_load(void);
void feedback_render(int16_t* stereo, size_t frames);
