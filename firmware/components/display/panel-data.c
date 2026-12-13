#include "alternate/program.h"

const uint8_t panel5[][2] = {
#include "ili9881-5inch.inc"
};
const size_t panel5_count = sizeof panel5 / sizeof panel5[0];

const uint8_t panel7[][2] = {
#include "ili9881-7inch.inc"
};
const size_t panel7_count = sizeof panel7 / sizeof panel7[0];

const uint8_t panel10[] = {
#include "ili79600a-10inch.inc"
};
const size_t panel10_bytes = sizeof panel10;
