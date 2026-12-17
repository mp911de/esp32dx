#include <string.h>

#include "input_usb.h"
#include "lighting.h"

enum {
	VENDOR = 0x1532,
	BASILISK_V3 = 0x0099,
	LIGHT_INTERFACE = 3,
	FRAME_INTERVAL_US = RAZER_PERIOD_MS * 1000,
	TRANSFER_TIMEOUT_US = 500000,
	RESPONSE_DELAY_US = 20000,
};

typedef enum {
	DETACHED,
	RENDER_FRAME,
	WRITING_FRAME,
	ENABLING_FRAME,
	READ_RESPONSE,
	READING_RESPONSE,
} LightingPhase;

static LightingPhase phase;
static InputUsbDevice device;
static uint64_t deadline_us;
static bool initialized;
static RazerColour frame[RAZER_LEDS];
static RazerColour shown[RAZER_LEDS];

static void next_frame(uint64_t time_us) {
	phase = RENDER_FRAME;
	deadline_us = time_us + FRAME_INTERVAL_US;
}

static void poll(uint64_t time_us) {
	if (time_us < deadline_us) {
		return;
	}
	if (phase == RENDER_FRAME) {
		razer_render_frame(frame);
		if (!initialized || memcmp(frame, shown, sizeof(frame)) != 0) {
			uint8_t report[RAZER_REPORT_SIZE];
			razer_set_custom_frame_report(report, frame);
			if (input_usb_feature_write(device, report, sizeof(report))) {
				phase = WRITING_FRAME;
				deadline_us = time_us + TRANSFER_TIMEOUT_US;
				return;
			}
		}
		next_frame(time_us);
	} else if (phase == READ_RESPONSE) {
		if (input_usb_feature_read(device, RAZER_REPORT_SIZE)) {
			phase = READING_RESPONSE;
			deadline_us = time_us + TRANSFER_TIMEOUT_US;
		} else {
			razer_initial_response(NULL, 0);
			next_frame(time_us);
		}
	}
}

static void on_transfer_complete(const uint8_t* reply, size_t size,
								 uint64_t time_us) {
	const bool complete = size == RAZER_REPORT_SIZE && time_us <= deadline_us;
	switch (phase) {
		case WRITING_FRAME:
			if (complete) {
				uint8_t report[RAZER_REPORT_SIZE];
				razer_enable_custom_frame_report(report);
				if (input_usb_feature_write(device, report, sizeof(report))) {
					phase = ENABLING_FRAME;
					deadline_us = time_us + TRANSFER_TIMEOUT_US;
					return;
				}
			}
			break;
		case ENABLING_FRAME:
			if (complete) {
				memcpy(shown, frame, sizeof(frame));
				if (!initialized) {
					initialized = true;
					phase = READ_RESPONSE;
					deadline_us = time_us + RESPONSE_DELAY_US;
					return;
				}
			}
			break;
		case READING_RESPONSE:
			razer_initial_response(reply, complete ? size : 0);
			break;
		default:
			return;
	}
	next_frame(time_us);
}

static void attach(InputUsbDevice mouse) {
	device = mouse;
	phase = RENDER_FRAME;
	deadline_us = 0;
	initialized = false;
}

static void detach(void) { phase = DETACHED; }

void razer_usb_start(void) {
	static const InputUsbDriver driver = {.vendor = VENDOR,
										  .product = BASILISK_V3,
										  .interface = LIGHT_INTERFACE,
										  .attach = attach,
										  .detach = detach,
										  .poll = poll,
										  .transferred = on_transfer_complete};
	(void)input_usb_driver(&driver);
}
