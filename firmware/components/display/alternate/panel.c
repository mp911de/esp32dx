#include "board-display.h"
#include "board-panel.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "program.h"

enum { ID = 1, POWER = 2, BRIGHTNESS = 3, TIMEOUT_MS = 100 };

static const DisplayPanel small = {
	{"Touch Display 2 5 inch", 720, 1280, 110, 2, 105, 100, 2, 100, 80000000,
	 DISPLAY_DSI_LANES, 1000, 2, DISPLAY_ROTATION_90},
	0x5d};
static const DisplayPanel medium = {
	{"Touch Display 2 7 inch", 720, 1280, 239, 33, 50, 20, 2, 30, 80000000,
	 DISPLAY_DSI_LANES, 1000, 2, DISPLAY_ROTATION_90},
	0x5d};
static const DisplayPanel large = {
	{"Touch Display 2 10.1 inch", 1200, 1920, 28, 10, 30, 238, 4, 28, 80000000,
	 DISPLAY_DSI_LANES, 1200, 1, DISPLAY_ROTATION_90},
	0x41};

static i2c_master_dev_handle_t mcu;
static esp_lcd_panel_io_handle_t io;

static void wait_ms(unsigned ms) { vTaskDelay(pdMS_TO_TICKS(ms - 1) + 2); }

static esp_err_t write_register(uint8_t reg, uint8_t value) {
	const uint8_t bytes[] = {reg, value};
	return i2c_master_transmit(mcu, bytes, sizeof bytes, TIMEOUT_MS);
}

esp_err_t display_panel_backlight(uint8_t duty) {
	if (!mcu) {
		return ESP_ERR_INVALID_STATE;
	}
	return write_register(BRIGHTNESS, duty ? duty | 0x80 : 0);
}

void display_panel_close(void) {
	if (io) {
		esp_lcd_panel_io_del(io);
		io = NULL;
	}
	if (mcu) {
		display_panel_backlight(0);
		write_register(POWER, 0);
		i2c_master_bus_rm_device(mcu);
		mcu = NULL;
	}
}

static esp_err_t start_panel(uint8_t* id) {
	const uint8_t reg = ID;
	esp_err_t err = i2c_master_transmit(mcu, &reg, 1, TIMEOUT_MS);
	if (err != ESP_OK) {
		return err;
	}
	wait_ms(6);
	err = i2c_master_receive(mcu, id, 1, TIMEOUT_MS);
	if (err != ESP_OK) {
		return err;
	}
	err = display_panel_backlight(0);
	if (err != ESP_OK) {
		return err;
	}
	err = write_register(POWER, 0);
	if (err != ESP_OK) {
		return err;
	}
	wait_ms(20);
	return write_register(POWER, 3);
}

esp_err_t display_panel_detect(i2c_master_bus_handle_t bus,
							   const DisplayPanel** found) {
	*found = NULL;
	if (mcu) {
		return ESP_ERR_INVALID_STATE;
	}
	for (unsigned attempt = 1;; attempt++) {
		esp_err_t probe = i2c_master_probe(bus, DISPLAY_PANEL_MCU, TIMEOUT_MS);
		if (probe == ESP_OK) {
			break;
		}
		if (probe != ESP_ERR_NOT_FOUND && probe != ESP_ERR_TIMEOUT) {
			return probe;
		}
		if (attempt == 20) {
			return ESP_ERR_NOT_FOUND;
		}
		wait_ms(100);
	}
	const i2c_device_config_t config = {.device_address = DISPLAY_PANEL_MCU,
										.scl_speed_hz = DISPLAY_I2C_HZ};
	esp_err_t err = i2c_master_bus_add_device(bus, &config, &mcu);
	if (err != ESP_OK) {
		return err;
	}
	uint8_t id = 0;
	err = start_panel(&id);
	if (err != ESP_OK) {
		display_panel_close();
		return err;
	}
	wait_ms(50);
	err = i2c_master_probe(bus, large.touch, TIMEOUT_MS);
	if (err == ESP_OK) {
		*found = &large;
	} else if (err == ESP_ERR_NOT_FOUND || err == ESP_ERR_TIMEOUT) {
		unsigned revision = id & 15;
		*found = revision == 8 || revision == 9 ? &small : &medium;
	} else {
		display_panel_close();
		return err;
	}
	return ESP_OK;
}

esp_err_t display_panel_init(esp_lcd_dsi_bus_handle_t dsi,
							 const DisplayPanel* panel) {
	if (!mcu || io) {
		return ESP_ERR_INVALID_STATE;
	}
	const esp_lcd_dbi_io_config_t config = {.lcd_cmd_bits = 8,
											.lcd_param_bits = 8};
	esp_err_t err = esp_lcd_new_panel_io_dbi(dsi, &config, &io);
	if (err != ESP_OK) {
		return err;
	}
	if (panel == &large) {
		const uint8_t unlock[] = {0x5a, 0xa5, 0};
		err = esp_lcd_panel_io_tx_param(io, 0xff, unlock, sizeof unlock);
		if (err != ESP_OK) {
			return err;
		}
		err = esp_lcd_panel_io_tx_param(io, 1, NULL, 0);
		if (err != ESP_OK) {
			return err;
		}
		wait_ms(5);
	}
	err = panel_program(io, panel == &large ? 10 : panel == &small ? 5 : 7);
	if (err != ESP_OK) {
		return err;
	}
	const uint8_t rgb565 = 0x55;
	err = esp_lcd_panel_io_tx_param(io, 0x3a, &rgb565, 1);
	if (err != ESP_OK) {
		return err;
	}
	err = esp_lcd_panel_io_tx_param(io, 0x11, NULL, 0);
	if (err != ESP_OK) {
		return err;
	}
	wait_ms(120);
	return ESP_OK;
}

esp_err_t display_panel_on(void) {
	if (!io) {
		return ESP_ERR_INVALID_STATE;
	}
	return esp_lcd_panel_io_tx_param(io, 0x29, NULL, 0);
}
