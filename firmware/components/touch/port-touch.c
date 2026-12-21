#include "port-touch.h"

#include "board-i2c.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "port-display.h"
#include "priority.h"
#include "task-stacks.h"
#include "touch-gestures.h"
#include "touch.h"

enum { POLL_MS = 10, ERRORS_TO_CANCEL = 20 };

static const char* const tag = "touch";
static esp_lcd_touch_handle_t chip;
static InputTouch input;
static DisplayPlacement placement;

static bool map_contact(int x, int y, uint16_t* across, uint16_t* down) {
	return display_point(&placement, (unsigned)x, (unsigned)y, across, down);
}

static void poll_touch(void* context) {
	(void)context;
	TouchContact contact = {0};
	unsigned errors = 0;
	while (true) {
		esp_lcd_touch_point_data_t points[CONFIG_ESP_LCD_TOUCH_MAX_POINTS];
		uint8_t fingers = 0;
		if (esp_lcd_touch_read_data(chip) != ESP_OK ||
			esp_lcd_touch_get_data(chip, points, &fingers,
								   CONFIG_ESP_LCD_TOUCH_MAX_POINTS) != ESP_OK) {
			if (++errors == ERRORS_TO_CANCEL) {
				input_touch_cancel(&input, contact.fingers != 0);
				contact.fingers = 0;
			}
		} else {
			errors = 0;
			contact.fingers = fingers;
			if (fingers) {
				contact.x = points[0].x;
				contact.y = points[0].y;
			}
			if (!display_touch_placement(&placement)) {
				input_touch_cancel(&input, contact.fingers != 0);
			} else {
				input_touch_report(&input, contact,
								   (uint64_t)esp_timer_get_time());
			}
		}
		vTaskDelay(pdMS_TO_TICKS(POLL_MS));
	}
}

esp_err_t touch_port_start(DisplayTouch display, InputSink sink) {
	const rpi_touch_display_2_info_t info = {
		.touch_address = display.address,
		.width = (uint16_t)display.size.width,
		.height = (uint16_t)display.size.height};
	esp_lcd_panel_io_handle_t io = NULL;
	i2c_master_bus_handle_t bus = NULL;
	esp_err_t result = board_i2c_start(&bus);
	if (result == ESP_OK) {
		result = touch_open(bus, &info, &io, &chip);
	}
	if (result != ESP_OK) {
		return result;
	}
	input_touch_start(&input, sink, map_contact);
	if (xTaskCreatePinnedToCore(poll_touch, "touch", STACK_TOUCH, NULL,
								PRIORITY_TOUCH, NULL, CORE_DEVICES) != pdPASS) {
		(void)esp_lcd_touch_del(chip);
		(void)esp_lcd_panel_io_del(io);
		return ESP_ERR_NO_MEM;
	}
	ESP_LOGI(tag, "Touch chip at 0x%02x", display.address);
	return ESP_OK;
}
