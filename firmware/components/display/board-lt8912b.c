#include "board-lt8912b.h"

#include "board-display.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static i2c_master_dev_handle_t banks[3];

typedef struct {
	uint8_t bank;
	uint8_t reg;
	uint8_t value;
} BridgeRegister;

static const BridgeRegister setup[] = {{0, 0x02, 0xf7},
									   {0, 0x08, 0xff},
									   {0, 0x09, 0xff},
									   {0, 0x0a, 0xff},
									   {0, 0x0b, 0x7c},
									   {0, 0x0c, 0xff},
									   {0, 0x31, 0xe1},
									   {0, 0x32, 0xe1},
									   {0, 0x33, 0x0c},
									   {0, 0x37, 0x00},
									   {0, 0x38, 0x22},
									   {0, 0x60, 0x82},
									   {0, 0x39, 0x45},
									   {0, 0x3a, 0x00},
									   {0, 0x3b, 0x00},
									   {0, 0x44, 0x31},
									   {0, 0x55, 0x44},
									   {0, 0x57, 0x01},
									   {0, 0x5a, 0x02},
									   {0, 0x3e, 0xd6},
									   {0, 0x3f, 0xd4},
									   {0, 0x41, 0x3c},
									   {1, 0x10, 0x01},
									   {1, 0x11, 0x10},
									   {1, 0x13, DISPLAY_DSI_LANES},
									   {1, 0x14, 0x00},
									   {1, 0x15, 0x00},
									   {1, 0x1a, 0x03},
									   {1, 0x1b, 0x03},
									   {1, 0x4e, 0x93},
									   {1, 0x4f, 0x3e},
									   {1, 0x50, 0x29},
									   {1, 0x51, 0x80},
									   {1, 0x1e, 0x4f},
									   {1, 0x1f, 0x5e},
									   {1, 0x20, 0x01},
									   {1, 0x21, 0x2c},
									   {1, 0x22, 0x01},
									   {1, 0x23, 0xfa},
									   {1, 0x24, 0x00},
									   {1, 0x25, 0xc8},
									   {1, 0x26, 0x00},
									   {1, 0x27, 0x5e},
									   {1, 0x28, 0x01},
									   {1, 0x29, 0x2c},
									   {1, 0x2a, 0x01},
									   {1, 0x2b, 0xfa},
									   {1, 0x2c, 0x00},
									   {1, 0x2d, 0xc8},
									   {1, 0x2e, 0x00},
									   {1, 0x42, 0x64},
									   {1, 0x43, 0x00},
									   {1, 0x44, 0x04},
									   {1, 0x45, 0x00},
									   {1, 0x46, 0x59},
									   {1, 0x47, 0x00},
									   {1, 0x48, 0xf2},
									   {1, 0x49, 0x06},
									   {1, 0x4a, 0x00},
									   {1, 0x4b, 0x72},
									   {1, 0x4c, 0x45},
									   {1, 0x4d, 0x00},
									   {1, 0x52, 0x08},
									   {1, 0x53, 0x00},
									   {1, 0x54, 0xb2},
									   {1, 0x55, 0x00},
									   {1, 0x56, 0xe4},
									   {1, 0x57, 0x0d},
									   {1, 0x58, 0x00},
									   {1, 0x59, 0xe4},
									   {1, 0x5a, 0x8a},
									   {1, 0x5b, 0x00},
									   {1, 0x5c, 0x34},
									   {1, 0x51, 0x00}};

static esp_err_t write_register(unsigned int bank, uint8_t reg, uint8_t value) {
	const uint8_t bytes[] = {reg, value};
	return i2c_master_transmit(banks[bank], bytes, sizeof(bytes), 100);
}

static esp_err_t write_word(uint8_t reg, unsigned int value) {
	esp_err_t result = write_register(1, reg, (uint8_t)value);
	if (result == ESP_OK) {
		result = write_register(1, (uint8_t)(reg + 1), (uint8_t)(value >> 8));
	}
	return result;
}

static esp_err_t open_banks(i2c_master_bus_handle_t bus) {
	for (unsigned int i = 0; i < 3; i++) {
		if (banks[i]) {
			continue;
		}
		const i2c_device_config_t config = {
			.dev_addr_length = I2C_ADDR_BIT_LEN_7,
			.device_address = DISPLAY_BRIDGE_MAIN + i,
			.scl_speed_hz = DISPLAY_I2C_HZ};
		esp_err_t result = i2c_master_bus_add_device(bus, &config, &banks[i]);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

esp_err_t display_bridge_connected(i2c_master_bus_handle_t bus,
								   bool* connected) {
	esp_err_t result = open_banks(bus);
	if (result != ESP_OK) {
		return result;
	}
	const uint8_t reg = 0xc1;
	uint8_t status = 0;
	result = i2c_master_transmit_receive(banks[0], &reg, 1, &status, 1, 100);
	ESP_LOGI("display", "HDMI bridge register C1h: %s, value 0x%02x",
			 esp_err_to_name(result), status);
	*connected = (status & 0x80) != 0;
	return result;
}

esp_err_t display_bridge_init(i2c_master_bus_handle_t bus) {
	esp_err_t result = open_banks(bus);
	for (size_t i = 0; result == ESP_OK && i < sizeof(setup) / sizeof(setup[0]);
		 i++) {
		result = write_register(setup[i].bank, setup[i].reg, setup[i].value);
	}
	if (result != ESP_OK) {
		return result;
	}
	const unsigned int words[][2] = {
		{0x1c, DISPLAY_HDMI_WIDTH},
		{0x34, DISPLAY_HDMI_WIDTH + DISPLAY_HDMI_HFP + DISPLAY_HDMI_HSYNC +
				   DISPLAY_HDMI_HBP},
		{0x36, DISPLAY_HDMI_HEIGHT + DISPLAY_HDMI_VFP + DISPLAY_HDMI_VSYNC +
				   DISPLAY_HDMI_VBP},
		{0x38, DISPLAY_HDMI_VBP},
		{0x3a, DISPLAY_HDMI_VFP},
		{0x3c, DISPLAY_HDMI_HBP},
		{0x3e, DISPLAY_HDMI_HFP}};
	for (size_t i = 0; result == ESP_OK && i < sizeof(words) / sizeof(words[0]);
		 i++) {
		result = write_word((uint8_t)words[i][0], words[i][1]);
	}
	const BridgeRegister finish[] = {{1, 0x18, DISPLAY_HDMI_HSYNC},
									 {1, 0x19, DISPLAY_HDMI_VSYNC},
									 {1, 0x2f, 0x0c},
									 {0, 0xab, 0x03},
									 {2, 0x3c, 0x41},
									 {2, 0x43, 0x57},
									 {2, 0x44, 0x10},
									 {2, 0x45, 0x08},
									 {2, 0x46, 0x00},
									 {2, 0x47, 0x00},
									 {0, 0xb2, 0x01},
									 {0, 0x7f, 0x00},
									 {0, 0x44, 0x31},
									 {0, 0x33, 0x0e}};
	for (size_t i = 0;
		 result == ESP_OK && i < sizeof(finish) / sizeof(finish[0]); i++) {
		result = write_register(finish[i].bank, finish[i].reg, finish[i].value);
	}
	if (result == ESP_OK) {
		result = write_register(0, 0x03, 0x7f);
		vTaskDelay(pdMS_TO_TICKS(10));
	}
	if (result == ESP_OK) {
		result = write_register(0, 0x03, 0xff);
	}
	if (result == ESP_OK) {
		result = write_register(0, 0x05, 0xfb);
		vTaskDelay(pdMS_TO_TICKS(10));
	}
	if (result == ESP_OK) {
		result = write_register(0, 0x05, 0xff);
	}
	return result;
}

void display_bridge_close(void) {
	for (unsigned int i = 0; i < 3; i++) {
		if (banks[i]) {
			i2c_master_bus_rm_device(banks[i]);
			banks[i] = NULL;
		}
	}
}
