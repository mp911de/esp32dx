#include "board-i2c.h"

enum {
	BUS_PORT = 0,
	BUS_SDA = 7,
	BUS_SCL = 8,
};

esp_err_t board_i2c_start(i2c_master_bus_handle_t* shared) {
	static i2c_master_bus_handle_t bus;
	if (bus == NULL) {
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
