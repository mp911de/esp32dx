#pragma once

#include <stdbool.h>
#include <stdint.h>

enum { TOUCH_PACKET_BYTES = 72, TOUCH_POINTS = 10 };

typedef enum { TOUCH_IGNORED, TOUCH_BAD_SUM, TOUCH_VALID } TouchKind;

typedef struct {
	TouchKind kind;
	unsigned int fingers;
	unsigned int x;
	unsigned int y;
} TouchReport;

TouchReport touch_parse(const uint8_t packet[TOUCH_PACKET_BYTES]);
