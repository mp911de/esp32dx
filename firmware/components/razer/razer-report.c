#include "razer-report.h"

#include <string.h>

enum {
	STATUS = 0,
	TRANSACTION = 1,
	DATA_SIZE = 5,
	COMMAND_CLASS = 6,
	COMMAND = 7,
	ARGUMENTS = 8,
	CHECKSUM = 88,
	CHECKED_FROM = 2,
};

enum {
	TRANSACTION_ID = 0x1F,
	CLASS_MATRIX = 0x0F,
	COMMAND_EFFECT = 0x02,
	COMMAND_FRAME = 0x03,
	EFFECT_SIZE = 0x0C,
	EFFECT_ID = ARGUMENTS + 2,
	EFFECT_CUSTOM_FRAME = 0x08,
	FRAME_SIZE = 0x47,
	FRAME_LAST_COLUMN = ARGUMENTS + 4,
	FRAME_COLOURS = ARGUMENTS + 5,
	STATUS_BUSY = 0x01,
	STATUS_SUCCESSFUL = 0x02,
};

static void begin(uint8_t report[RAZER_REPORT], uint8_t command, uint8_t size) {
	memset(report, 0, RAZER_REPORT);
	report[TRANSACTION] = TRANSACTION_ID;
	report[DATA_SIZE] = size;
	report[COMMAND_CLASS] = CLASS_MATRIX;
	report[COMMAND] = command;
}

static void seal(uint8_t report[RAZER_REPORT]) {
	uint8_t checksum = 0;
	for (int index = CHECKED_FROM; index < CHECKSUM; index++) {
		checksum ^= report[index];
	}
	report[CHECKSUM] = checksum;
}

void razer_frame_report(uint8_t report[RAZER_REPORT],
						const RazerColour leds[RAZER_LEDS]) {
	begin(report, COMMAND_FRAME, FRAME_SIZE);
	report[FRAME_LAST_COLUMN] = RAZER_LEDS - 1;
	for (int led = 0; led < RAZER_LEDS; led++) {
		report[FRAME_COLOURS + (led * 3)] = leds[led].red;
		report[FRAME_COLOURS + (led * 3) + 1] = leds[led].green;
		report[FRAME_COLOURS + (led * 3) + 2] = leds[led].blue;
	}
	seal(report);
}

void razer_effect_report(uint8_t report[RAZER_REPORT]) {
	begin(report, COMMAND_EFFECT, EFFECT_SIZE);
	report[EFFECT_ID] = EFFECT_CUSTOM_FRAME;
	seal(report);
}

bool razer_accepted(const uint8_t* reply, size_t size) {
	return size == RAZER_REPORT &&
		   (reply[STATUS] == STATUS_SUCCESSFUL || reply[STATUS] == STATUS_BUSY);
}
