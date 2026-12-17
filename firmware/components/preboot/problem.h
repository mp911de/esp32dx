#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
	char reason[64];
	char details[3][56];
	char footer[5][80];
} Problem;

void problem_draw(const Problem* problem, uint16_t* pixels, size_t stride);
