#include "board-panel.h"

#include "board-display.h"
#include "esp_lcd_panel_io.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

enum {
	REG_ID = 1,
	REG_POWERON = 2,
	REG_PWM = 3,
	PWM_ENABLE = 0x80,
	POWER_RELEASED = 3,
	PROBE_ATTEMPTS = 20
};

static const char* const tag = "panel";
static i2c_master_dev_handle_t mcu;
static esp_lcd_panel_io_handle_t io;

static void sleep_ms(uint32_t ms) { vTaskDelay(pdMS_TO_TICKS(ms) + 1); }

static esp_err_t read_register(uint8_t reg, uint8_t* value) {
	esp_err_t result = i2c_master_transmit(mcu, &reg, 1, 50);
	if (result == ESP_OK) {
		sleep_ms(6);
		result = i2c_master_receive(mcu, value, 1, 50);
	}
	return result;
}

static esp_err_t write_register(const char* step, uint8_t reg, uint8_t value) {
	const uint8_t bytes[] = {reg, value};
	esp_err_t result = i2c_master_transmit(mcu, bytes, sizeof(bytes), 50);
	if (result != ESP_OK) {
		ESP_LOGE(tag,
				 "Panel %s: write 0x%02x to register %u at 0x45 failed: %s",
				 step, value, reg, esp_err_to_name(result));
		return result;
	}
	uint8_t back = 0;
	result = read_register(reg, &back);
	if (result == ESP_OK) {
		ESP_LOGI(tag, "Panel %s: register %u wrote 0x%02x read 0x%02x", step,
				 reg, value, back);
	} else {
		ESP_LOGI(tag, "Panel %s: register %u wrote 0x%02x, read back: %s", step,
				 reg, value, esp_err_to_name(result));
	}
	return ESP_OK;
}

esp_err_t display_panel_detect(i2c_master_bus_handle_t bus,
							   const DisplayPanel** found) {
	esp_err_t result = ESP_ERR_NOT_FOUND;
	for (unsigned int attempt = 0; attempt < PROBE_ATTEMPTS; attempt++) {
		result = i2c_master_probe(bus, DISPLAY_PANEL_MCU, 50);
		if (result == ESP_OK) {
			break;
		}
		sleep_ms(100);
	}
	if (result != ESP_OK) {
		return ESP_ERR_NOT_FOUND;
	}
	const i2c_device_config_t config = {.device_address = DISPLAY_PANEL_MCU,
										.scl_speed_hz = DISPLAY_I2C_HZ};
	result = i2c_master_bus_add_device(bus, &config, &mcu);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Panel MCU device at 0x45 failed: %s",
				 esp_err_to_name(result));
		return result;
	}
	uint8_t id = 0;
	result = read_register(REG_ID, &id);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Panel ID read at 0x45 failed: %s",
				 esp_err_to_name(result));
		return result;
	}
	uint8_t power = 0;
	uint8_t backlight = 0;
	(void)read_register(REG_POWERON, &power);
	(void)read_register(REG_PWM, &backlight);
	ESP_LOGI(tag, "Panel ID 0x%02x, found with power 0x%02x, backlight 0x%02x",
			 id, power, backlight);
	result = write_register("backlight off", REG_PWM, 0);
	if (result == ESP_OK) {
		result = write_register("reset assert", REG_POWERON, 0);
	}
	if (result != ESP_OK) {
		return result;
	}
	sleep_ms(20);
	result = write_register("power on and reset release", REG_POWERON,
							POWER_RELEASED);
	if (result != ESP_OK) {
		return result;
	}
	sleep_ms(50);
	const bool gt911 =
		i2c_master_probe(bus, DISPLAY_PANEL_TOUCH_GT911, 50) == ESP_OK;
	const bool ili =
		i2c_master_probe(bus, DISPLAY_PANEL_TOUCH_ILI79600A, 50) == ESP_OK;
	ESP_LOGI(tag, "Panel touch: GT911 at 0x5d %s, ILI79600A at 0x41 %s",
			 gt911 ? "answers" : "silent", ili ? "answers" : "silent");
	const unsigned int row = ili                                      ? 2U
							 : ((id & 15U) == 8U || (id & 15U) == 9U) ? 0U
																	  : 1U;
	*found = &display_panels[row];
	ESP_LOGI(tag, "Panel row: %s %ux%u", (*found)->mode.name,
			 (*found)->mode.width, (*found)->mode.height);
	return ESP_OK;
}

static esp_err_t send(const char* step, int command, const uint8_t* params,
					  size_t size) {
	const esp_err_t result =
		esp_lcd_panel_io_tx_param(io, command, params, size);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Panel DSI %s: command 0x%02x failed: %s", step, command,
				 esp_err_to_name(result));
	}
	return result;
}

static esp_err_t send_pairs(const DisplayPanel* panel) {
	unsigned int pages = 0;
	for (size_t i = 0; i < panel->pair_count; i++) {
		const uint8_t command = panel->pairs[i][0];
		const uint8_t value = panel->pairs[i][1];
		const uint8_t page[] = {0x98, 0x81, value};
		const bool select_page = command == 0xff;
		if (select_page) {
			ESP_LOGI(tag, "Panel init page %u", value);
			pages++;
		}
		const esp_err_t result = send(
			"init", command, select_page ? page : &value, select_page ? 3 : 1);
		if (result != ESP_OK) {
			return result;
		}
	}
	ESP_LOGI(tag, "Panel init sent %zu commands on %u pages", panel->pair_count,
			 pages);
	const uint8_t command_page[] = {0x98, 0x81, 0x00};
	const esp_err_t result =
		send("page 0", 0xff, command_page, sizeof(command_page));
	if (result != ESP_OK) {
		return result;
	}
	const uint8_t zero = 0;
	return send("tear mode", 0x35, &zero, 1);
}

static esp_err_t send_stream(const DisplayPanel* panel) {
	size_t count = 0;
	unsigned int pages = 0;
	for (size_t at = 0; at < panel->stream_bytes;) {
		const uint8_t length = panel->stream[at];
		if (length == 0 || at + 1U + length > panel->stream_bytes) {
			return ESP_ERR_INVALID_SIZE;
		}
		const uint8_t* bytes = panel->stream + at + 1;
		if (bytes[0] == 0xff && length == 4) {
			ESP_LOGI(tag, "Panel init page 0x%02x", bytes[3]);
			pages++;
		}
		const esp_err_t result = send("init", bytes[0], bytes + 1, length - 1U);
		if (result != ESP_OK) {
			return result;
		}
		at += 1U + length;
		count++;
	}
	ESP_LOGI(tag, "Panel init sent %zu commands on %u pages", count, pages);
	return ESP_OK;
}

esp_err_t display_panel_init(esp_lcd_dsi_bus_handle_t dsi,
							 const DisplayPanel* panel) {
	const esp_lcd_dbi_io_config_t config = {.lcd_cmd_bits = 8,
											.lcd_param_bits = 8};
	esp_err_t result = esp_lcd_new_panel_io_dbi(dsi, &config, &io);
	if (result != ESP_OK) {
		ESP_LOGE(tag, "Panel DSI command channel failed: %s",
				 esp_err_to_name(result));
		return result;
	}
	if (panel->soft_reset) {
		const uint8_t page[] = {0x5a, 0xa5, 0x00};
		result = send("page 0", 0xff, page, sizeof(page));
		if (result == ESP_OK) {
			result = send("soft reset", 0x01, NULL, 0);
		}
		if (result != ESP_OK) {
			return result;
		}
		sleep_ms(5);
		ESP_LOGI(tag, "Panel soft reset sent");
	}
	result = panel->pairs ? send_pairs(panel) : send_stream(panel);
	if (result != ESP_OK) {
		return result;
	}
	const uint8_t rgb565 = 0x55;
	result = send("pixel format", 0x3a, &rgb565, 1);
	if (result != ESP_OK) {
		return result;
	}
	result = send("sleep out", 0x11, NULL, 0);
	if (result != ESP_OK) {
		return result;
	}
	sleep_ms(120);
	ESP_LOGI(tag, "Panel sleep out sent");
	return ESP_OK;
}

esp_err_t display_panel_on(void) {
	const esp_err_t result = send("display on", 0x29, NULL, 0);
	if (result == ESP_OK) {
		ESP_LOGI(tag, "Panel display on sent");
	}
	return result;
}

esp_err_t display_panel_backlight(uint8_t duty) {
	return write_register("backlight", REG_PWM,
						  duty ? (uint8_t)(PWM_ENABLE | duty) : 0);
}

void display_panel_close(void) {
	if (mcu) {
		(void)write_register("backlight off", REG_PWM, 0);
		(void)write_register("power off", REG_POWERON, 0);
		(void)i2c_master_bus_rm_device(mcu);
		mcu = NULL;
	}
	if (io) {
		(void)esp_lcd_panel_io_del(io);
		io = NULL;
	}
}
