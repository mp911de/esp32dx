#pragma once

#include <stdbool.h>
#include <stddef.h>

#include "specs.h"

enum { LABEL_LINES = 4, LABEL_COLUMNS = 20, LABEL_CELL_X = 6, LABEL_CELL_Y = 9 };

typedef char LabelText[LABEL_LINES][LABEL_COLUMNS + 1];

void label_text(LabelText text, const VideoSpec* video, unsigned int mbps);
bool label_ink(const LabelText text, unsigned int x, unsigned int y);
