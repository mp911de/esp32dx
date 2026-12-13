#include "razer.h"

#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "input_usb.h"
#include "priority.h"

enum {
	VENDOR = 0x1532,
	BASILISK_V3 = 0x0099,
	LIGHT_INTERFACE = 3,
	PERIOD_MS = RAZER_PERIOD_MS,
	TRANSFER_MS = 500,
	REPLY_MS = 20,
	STACK = 3072,
};

static const char* const TAG = "razer";

static RazerPaint* paint;
static void* paint_context;
static InputUsbDevice device;
static StaticSemaphore_t done_memory;
static SemaphoreHandle_t done;
static atomic_bool attached;
static atomic_bool lighting;
static atomic_uint plugged;
static atomic_size_t moved;
static uint8_t reply[RAZER_REPORT];

static bool finished(bool requested) {
	return requested &&
		   xSemaphoreTake(done, pdMS_TO_TICKS(TRANSFER_MS)) == pdTRUE &&
		   atomic_load(&moved) == RAZER_REPORT;
}

static bool send(const uint8_t report[RAZER_REPORT]) {
	(void)xSemaphoreTake(done, 0);
	return finished(input_usb_feature_write(device, report, RAZER_REPORT));
}

static void greet(void) {
	vTaskDelay(pdMS_TO_TICKS(REPLY_MS));
	(void)xSemaphoreTake(done, 0);
	if (!finished(input_usb_feature_read(device, RAZER_REPORT))) {
		ESP_LOGW(TAG, "Basilisk V3 lights gave no reply");
	} else if (razer_accepted(reply, sizeof(reply))) {
		ESP_LOGI(TAG, "Basilisk V3 lights took the first frame, status %02x",
				 reply[0]);
	} else {
		ESP_LOGW(TAG, "Basilisk V3 lights answered status %02x", reply[0]);
	}
}

static void light(void) {
	RazerColour shown[RAZER_LEDS];
	unsigned greeted = 0;
	while (atomic_load(&attached)) {
		const unsigned plug = atomic_load(&plugged);
		RazerColour leds[RAZER_LEDS] = {0};
		paint(paint_context, leds);
		if (plug != greeted || memcmp(leds, shown, sizeof(leds)) != 0) {
			uint8_t report[RAZER_REPORT];
			razer_frame_report(report, leds);
			bool sent = send(report);
			razer_effect_report(report);
			sent = sent && send(report);
			if (sent && plug != greeted) {
				greet();
			}
			if (sent) {
				memcpy(shown, leds, sizeof(shown));
				greeted = plug;
			}
		}
		vTaskDelay(pdMS_TO_TICKS(PERIOD_MS));
	}
}

static void run(void* unused) {
	(void)unused;
	do {
		light();
		atomic_store(&lighting, false);
	} while (atomic_load(&attached) && !atomic_exchange(&lighting, true));
	vTaskDelete(NULL);
}

static void attach(InputUsbDevice mouse) {
	device = mouse;
	atomic_fetch_add(&plugged, 1);
	atomic_store(&attached, true);
	if (!atomic_exchange(&lighting, true) &&
		xTaskCreate(run, "razer", STACK, NULL, PRIORITY_RAZER, NULL) !=
			pdPASS) {
		atomic_store(&lighting, false);
		ESP_LOGW(TAG, "Basilisk V3 lights have no memory for their task");
	}
}

static void detach(void) { atomic_store(&attached, false); }

static void transferred(const uint8_t* answer, size_t size) {
	if (answer != NULL && size == RAZER_REPORT) {
		memcpy(reply, answer, RAZER_REPORT);
	}
	atomic_store(&moved, size);
	xSemaphoreGive(done);
}

bool razer_start(RazerPaint* painter, void* context) {
	static const InputUsbDriver driver = {.vendor = VENDOR,
										  .product = BASILISK_V3,
										  .interface = LIGHT_INTERFACE,
										  .attach = attach,
										  .detach = detach,
										  .transferred = transferred};
	paint = painter;
	paint_context = context;
	done = xSemaphoreCreateBinaryStatic(&done_memory);
	return input_usb_driver(&driver);
}
