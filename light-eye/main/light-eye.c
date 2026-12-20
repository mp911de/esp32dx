#include <inttypes.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/uart.h"
#include "esp_err.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
	PIN_SDA = 5,
	PIN_SCL = 6,
	PIN_OUT = 2,
	OUT_BAUD = 9600,
	SENSOR = 0x53,
	SENSOR_HZ = 100000,
	REG_CONTROL = 0x00,
	REG_RATE = 0x04,
	REG_GAIN = 0x05,
	REG_PART = 0x06,
	REG_STATUS = 0x07,
	REG_DATA = 0x0d,
	ACTIVE = 0x02,
	BITS_18_EVERY_100_MS = 0x22,
	GAIN_18 = 0x04,
	GAIN = 18,
	STATUS_NEW = 0x08,
	PART_LTR308 = 0xb,
	FULL_SCALE = 0x3ffff,
	TIMEOUT_MS = 50,
	STALE_MS = 500
};

static i2c_master_dev_handle_t sensor;
static i2c_master_bus_handle_t bus;
static uint32_t number;
static uint32_t pulled_up;

static bool put(uint8_t reg, uint8_t value) {
	const uint8_t bytes[] = {reg, value};
	return i2c_master_transmit(sensor, bytes, sizeof(bytes), TIMEOUT_MS) ==
		   ESP_OK;
}

static bool get(uint8_t reg, uint8_t* bytes, size_t size) {
	return i2c_master_transmit_receive(sensor, &reg, 1, bytes, size,
									   TIMEOUT_MS) == ESP_OK;
}

static void say(const char* text) {
	char line[64];
	uint8_t sum = 0;
	for (const char* at = text; *at != '\0'; at++) {
		sum ^= (uint8_t)*at;
	}
	const int size = snprintf(line, sizeof(line), "%s*%02x\r\n", text, sum);
	if (size > 0 && (size_t)size < sizeof(line)) {
		(void)uart_write_bytes(UART_NUM_1, line, (size_t)size);
		(void)fputs(line, stdout);
		(void)fflush(stdout);
	}
}

static uint32_t find_pull_ups(void) {
	static const uint8_t pins[] = {1, 2, 3, 4, 5, 6, 7, 8, 9};
	uint32_t found = 0;
	for (size_t i = 0; i < sizeof(pins); i++) {
		const gpio_config_t input = {.pin_bit_mask = 1ULL << pins[i],
									 .mode = GPIO_MODE_INPUT,
									 .pull_down_en = GPIO_PULLDOWN_ENABLE};
		ESP_ERROR_CHECK(gpio_config(&input));
		vTaskDelay(2);
		found |= (uint32_t)gpio_get_level(pins[i]) << pins[i];
		ESP_ERROR_CHECK(gpio_reset_pin(pins[i]));
	}
	return found;
}

static void report_missing(void) {
	char text[56];
	int used = snprintf(text, sizeof(text),
						"EYE %" PRIu32 " no-sensor pulled-up=%03" PRIx32 " found",
						number++, pulled_up);
	for (uint8_t address = 8; address < 0x78; address++) {
		if (i2c_master_probe(bus, address, 10) == ESP_OK &&
			(size_t)used + 4 < sizeof(text)) {
			used += snprintf(text + used, sizeof(text) - (size_t)used, " %02x",
							 address);
		}
	}
	say(text);
}

static bool start_sensor(void) {
	char text[48];
	uint8_t part = 0;
	if (!get(REG_PART, &part, 1)) {
		report_missing();
		return false;
	}
	if (part >> 4 != PART_LTR308) {
		(void)snprintf(text, sizeof(text), "EYE %" PRIu32 " part=%02x",
					   number++, part);
		say(text);
		return false;
	}
	return put(REG_RATE, BITS_18_EVERY_100_MS) && put(REG_GAIN, GAIN_18) &&
		   put(REG_CONTROL, ACTIVE);
}

static void watch(void) {
	int64_t last = esp_timer_get_time();
	while (esp_timer_get_time() - last < STALE_MS * 1000) {
		uint8_t status = 0;
		uint8_t data[3];
		if (!get(REG_STATUS, &status, 1)) {
			return;
		}
		if ((status & STATUS_NEW) == 0) {
			vTaskDelay(1);
			continue;
		}
		if (!get(REG_DATA, data, sizeof(data))) {
			return;
		}
		last = esp_timer_get_time();
		const uint32_t raw = (uint32_t)(data[2] & 0x0f) << 16 |
							 (uint32_t)data[1] << 8 | data[0];
		const uint32_t millilux = raw * 600U / GAIN;
		char text[48];
		(void)snprintf(text, sizeof(text), "EYE %" PRIu32 " %" PRIu32 " %" PRIu32 "%s",
					   number++, raw, millilux, raw >= FULL_SCALE ? " full" : "");
		say(text);
	}
}

void app_main(void) {
	pulled_up = find_pull_ups();
	const uart_config_t out = {.baud_rate = OUT_BAUD,
							   .data_bits = UART_DATA_8_BITS,
							   .parity = UART_PARITY_DISABLE,
							   .stop_bits = UART_STOP_BITS_1,
							   .source_clk = UART_SCLK_DEFAULT};
	ESP_ERROR_CHECK(uart_driver_install(UART_NUM_1, 256, 1024, 0, NULL, 0));
	ESP_ERROR_CHECK(uart_param_config(UART_NUM_1, &out));
	ESP_ERROR_CHECK(uart_set_pin(UART_NUM_1, PIN_OUT, UART_PIN_NO_CHANGE,
								 UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE));
	const i2c_master_bus_config_t bus_config = {
		.i2c_port = I2C_NUM_0,
		.sda_io_num = PIN_SDA,
		.scl_io_num = PIN_SCL,
		.clk_source = I2C_CLK_SRC_DEFAULT,
		.glitch_ignore_cnt = 7,
		.flags.enable_internal_pullup = true};
	const i2c_device_config_t sensor_config = {.device_address = SENSOR,
											   .scl_speed_hz = SENSOR_HZ};
	ESP_ERROR_CHECK(i2c_new_master_bus(&bus_config, &bus));
	ESP_ERROR_CHECK(i2c_master_bus_add_device(bus, &sensor_config, &sensor));
	while (true) {
		vTaskDelay(pdMS_TO_TICKS(500));
		(void)i2c_master_bus_reset(bus);
		if (start_sensor()) {
			watch();
		}
	}
}
