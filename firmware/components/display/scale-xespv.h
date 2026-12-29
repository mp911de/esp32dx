#pragma once

#include <stddef.h>
#include <stdint.h>

void scale_turn(const uint16_t* row, ptrdiff_t next, uint16_t* to,
				ptrdiff_t across, ptrdiff_t down, unsigned int groups);
void scale_blend(const uint16_t* above, const uint16_t* below, uint16_t* to,
				 unsigned int vectors);
void scale_sum(const uint16_t* pixels, unsigned int vectors, uint32_t state[8]);
