#include <stdatomic.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "input_usb.h"
#include "lighting.h"
#include "priority.h"

enum {
	VENDOR = 0x1532,
	BASILISK_V3 = 0x0099,
	LIGHT_INTERFACE = 3,
	FRAME_INTERVAL_MS = RAZER_PERIOD_MS,
	TRANSFER_TIMEOUT_MS = 500,
	RESPONSE_DELAY_MS = 20,
	LIGHTING_TASK_STACK_SIZE = 3072,
};

static const char* const TAG = "razer";

static InputUsbDevice device;
static StaticSemaphore_t transfer_semaphore_storage;
static SemaphoreHandle_t transfer_complete;
static atomic_bool attached;
static atomic_bool lighting_task_running;
static atomic_uint connection_id;
static atomic_size_t transferred_bytes;
static uint8_t response[RAZER_REPORT_SIZE];

static bool wait_for_transfer(bool transfer_started) {
	return transfer_started &&
		   xSemaphoreTake(transfer_complete,
						  pdMS_TO_TICKS(TRANSFER_TIMEOUT_MS)) == pdTRUE &&
		   atomic_load(&transferred_bytes) == RAZER_REPORT_SIZE;
}

static bool send_feature_report(const uint8_t report[RAZER_REPORT_SIZE]) {
	(void)xSemaphoreTake(transfer_complete, 0);
	return wait_for_transfer(
		input_usb_feature_write(device, report, RAZER_REPORT_SIZE));
}

static void read_initial_response(void) {
	vTaskDelay(pdMS_TO_TICKS(RESPONSE_DELAY_MS));
	(void)xSemaphoreTake(transfer_complete, 0);
	if (!wait_for_transfer(input_usb_feature_read(device, RAZER_REPORT_SIZE))) {
		ESP_LOGW(TAG, "Basilisk V3 lights gave no reply");
	} else if (razer_response_accepted(response, sizeof(response))) {
		ESP_LOGI(TAG, "Basilisk V3 lights took the first frame, status %02x",
				 response[0]);
	} else {
		ESP_LOGW(TAG, "Basilisk V3 lights answered status %02x", response[0]);
	}
}

static void update_lighting(void) {
	RazerColour last_frame[RAZER_LEDS];
	unsigned initialized_connection_id = 0;
	while (atomic_load(&attached)) {
		const unsigned current_connection_id = atomic_load(&connection_id);
		RazerColour leds[RAZER_LEDS] = {0};
		razer_render_frame(leds);
		if (current_connection_id != initialized_connection_id ||
			memcmp(leds, last_frame, sizeof(leds)) != 0) {
			uint8_t report[RAZER_REPORT_SIZE];
			razer_set_custom_frame_report(report, leds);
			bool sent = send_feature_report(report);
			razer_enable_custom_frame_report(report);
			sent = sent && send_feature_report(report);
			if (sent && current_connection_id != initialized_connection_id) {
				read_initial_response();
			}
			if (sent) {
				memcpy(last_frame, leds, sizeof(last_frame));
				initialized_connection_id = current_connection_id;
			}
		}
		vTaskDelay(pdMS_TO_TICKS(FRAME_INTERVAL_MS));
	}
}

static void lighting_task(void* unused) {
	(void)unused;
	do {
		update_lighting();
		atomic_store(&lighting_task_running, false);
	} while (atomic_load(&attached) &&
			 !atomic_exchange(&lighting_task_running, true));
	vTaskDelete(NULL);
}

static void attach(InputUsbDevice mouse) {
	device = mouse;
	atomic_fetch_add(&connection_id, 1);
	atomic_store(&attached, true);
	if (!atomic_exchange(&lighting_task_running, true) &&
		xTaskCreatePinnedToCore(lighting_task, "razer",
								LIGHTING_TASK_STACK_SIZE, NULL, PRIORITY_RAZER,
								NULL, CORE_DEVICES) != pdPASS) {
		atomic_store(&lighting_task_running, false);
		ESP_LOGW(TAG, "Basilisk V3 lights have no memory for their task");
	}
}

static void detach(void) { atomic_store(&attached, false); }

static void on_transfer_complete(const uint8_t* response_data, size_t size) {
	if (response_data != NULL && size == RAZER_REPORT_SIZE) {
		memcpy(response, response_data, RAZER_REPORT_SIZE);
	}
	atomic_store(&transferred_bytes, size);
	xSemaphoreGive(transfer_complete);
}

void razer_usb_start(void) {
	static const InputUsbDriver driver = {.vendor = VENDOR,
										  .product = BASILISK_V3,
										  .interface = LIGHT_INTERFACE,
										  .attach = attach,
										  .detach = detach,
										  .transferred = on_transfer_complete};
	transfer_complete =
		xSemaphoreCreateBinaryStatic(&transfer_semaphore_storage);
	(void)input_usb_driver(&driver);
}
