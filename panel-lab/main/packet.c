#include "packet.h"

enum { PACKET_ID = 0x5b, LENGTH_AT = 2, POINTS_AT = 4, POINT_BYTES = 5 };

TouchReport touch_parse(const uint8_t packet[TOUCH_PACKET_BYTES]) {
	TouchReport report = {.kind = TOUCH_IGNORED};
	if (packet[0] != PACKET_ID || packet[LENGTH_AT] != TOUCH_PACKET_BYTES) {
		return report;
	}
	uint8_t sum = 0;
	for (unsigned int i = 0; i < TOUCH_PACKET_BYTES; i++) {
		sum = (uint8_t)(sum + packet[i]);
	}
	if (sum != 0) {
		report.kind = TOUCH_BAD_SUM;
		return report;
	}
	report.kind = TOUCH_VALID;
	for (unsigned int i = 0; i < TOUCH_POINTS; i++) {
		const uint8_t* const point = packet + POINTS_AT + POINT_BYTES * i;
		if (point[0] == 0xff && point[1] == 0xff && point[2] == 0xff &&
			point[3] == 0xff) {
			continue;
		}
		if (report.fingers++ == 0) {
			report.x = (unsigned int)(point[0] << 8 | point[1]);
			report.y = (unsigned int)(point[2] << 8 | point[3]);
		}
	}
	return report;
}
