#include "board-i2c.h"

#include "driver/gpio.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

enum {
	BUS_PORT = 0,
	BUS_SDA = 7,
	BUS_SCL = 8,
	HALF_CLOCK_US = 5,
	RELEASE_CLOCKS = 9,
};

static const char* const tag = "i2c";

static void drive(gpio_num_t pin, uint32_t level) {
	(void)gpio_set_level(pin, level);
	esp_rom_delay_us(HALF_CLOCK_US);
}

static esp_err_t release_bus(void) {
	(void)gpio_set_level(BUS_SDA, 1);
	(void)gpio_set_level(BUS_SCL, 1);
	const gpio_config_t wires = {
		.pin_bit_mask = 1ULL << BUS_SDA | 1ULL << BUS_SCL,
		.mode = GPIO_MODE_INPUT_OUTPUT_OD,
		.pull_up_en = GPIO_PULLUP_ENABLE};
	ESP_RETURN_ON_ERROR(gpio_config(&wires), tag, "Bus wires");
	esp_rom_delay_us(HALF_CLOCK_US);
	const bool held = gpio_get_level(BUS_SDA) == 0;
	unsigned int clocks = 0;
	drive(BUS_SCL, 0);
	while (gpio_get_level(BUS_SDA) == 0 && clocks < RELEASE_CLOCKS) {
		drive(BUS_SCL, 1);
		drive(BUS_SCL, 0);
		clocks++;
	}
	const bool released = gpio_get_level(BUS_SDA) != 0;
	drive(BUS_SDA, 0);
	drive(BUS_SCL, 1);
	drive(BUS_SDA, 1);
	if (held || clocks != 0) {
		ESP_LOGW(tag, "A chip was still sending at startup, %s after %u clocks",
				 released ? "released" : "not released", clocks);
	}
	return ESP_OK;
}

esp_err_t board_i2c_start(i2c_master_bus_handle_t* shared) {
	static i2c_master_bus_handle_t bus;
	if (bus == NULL) {
		ESP_RETURN_ON_ERROR(release_bus(), tag, "Bus release");
		const i2c_master_bus_config_t config = {
			.i2c_port = BUS_PORT,
			.sda_io_num = BUS_SDA,
			.scl_io_num = BUS_SCL,
			.clk_source = I2C_CLK_SRC_DEFAULT,
			.glitch_ignore_cnt = 7,
			.flags.enable_internal_pullup = true};
		const esp_err_t result = i2c_new_master_bus(&config, &bus);
		if (result != ESP_OK) {
			return result;
		}
	}
	*shared = bus;
	return ESP_OK;
}
