#include "razer-report.h"

#include <string.h>

enum {
	STATUS = 0,
	TRANSACTION_OFFSET = 1,
	DATA_SIZE = 5,
	COMMAND_CLASS = 6,
	COMMAND = 7,
	ARGUMENTS = 8,
	CHECKSUM = 88,
	CHECKSUM_START = 2,
};

enum {
	TRANSACTION_ID = 0x1F,
	CLASS_MATRIX = 0x0F,
	COMMAND_SET_MATRIX_EFFECT = 0x02,
	COMMAND_SET_CUSTOM_FRAME = 0x03,
	EFFECT_DATA_SIZE = 0x0C,
	EFFECT_ID = ARGUMENTS + 2,
	EFFECT_CUSTOM_FRAME = 0x08,
	FRAME_DATA_SIZE = 0x47,
	FRAME_LAST_COLUMN = ARGUMENTS + 4,
	FRAME_COLOURS = ARGUMENTS + 5,
	STATUS_BUSY = 0x01,
	STATUS_SUCCESSFUL = 0x02,
};

static void init_matrix_report(uint8_t report[RAZER_REPORT_SIZE],
							   uint8_t command, uint8_t size) {
	memset(report, 0, RAZER_REPORT_SIZE);
	report[TRANSACTION_OFFSET] = TRANSACTION_ID;
	report[DATA_SIZE] = size;
	report[COMMAND_CLASS] = CLASS_MATRIX;
	report[COMMAND] = command;
}

static void set_report_checksum(uint8_t report[RAZER_REPORT_SIZE]) {
	uint8_t checksum = 0;
	for (int index = CHECKSUM_START; index < CHECKSUM; index++) {
		checksum ^= report[index];
	}
	report[CHECKSUM] = checksum;
}

void razer_set_custom_frame_report(uint8_t report[RAZER_REPORT_SIZE],
								   const RazerColour leds[RAZER_LEDS]) {
	init_matrix_report(report, COMMAND_SET_CUSTOM_FRAME, FRAME_DATA_SIZE);
	report[FRAME_LAST_COLUMN] = RAZER_LEDS - 1;
	for (int led = 0; led < RAZER_LEDS; led++) {
		report[FRAME_COLOURS + (led * 3)] = leds[led].red;
		report[FRAME_COLOURS + (led * 3) + 1] = leds[led].green;
		report[FRAME_COLOURS + (led * 3) + 2] = leds[led].blue;
	}
	set_report_checksum(report);
}

void razer_enable_custom_frame_report(uint8_t report[RAZER_REPORT_SIZE]) {
	init_matrix_report(report, COMMAND_SET_MATRIX_EFFECT, EFFECT_DATA_SIZE);
	report[EFFECT_ID] = EFFECT_CUSTOM_FRAME;
	set_report_checksum(report);
}

bool razer_response_accepted(const uint8_t* response, size_t size) {
	return size == RAZER_REPORT_SIZE &&
		   (response[STATUS] == STATUS_SUCCESSFUL ||
			response[STATUS] == STATUS_BUSY);
}
