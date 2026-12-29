#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

bool mt32_start(const void* image, size_t length);
void mt32_reset(void);
bool mt32_ready(void);
void mt32_midi(uint8_t byte);
void mt32_mix(int16_t* stereo, unsigned frames);

#ifdef __cplusplus
}
#endif
