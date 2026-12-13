#include <inttypes.h>

#include "board-i2c.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "port-sound.h"
#include "priority.h"

enum {
	CODEC_ADDRESS = 0x18,
	CODEC_POWER = 6,
	CODEC_MCLK = 13,
	CODEC_SCLK = 12,
	CODEC_LRCK = 10,
	CODEC_DIN = 9,
	DEFAULT_VOLUME = 76,
	TASK_STACK = 4096
};

static const char* const tag = "sound";
static Sound sound;
static SemaphoreHandle_t lock;
static SemaphoreHandle_t control_lock;
static i2c_master_dev_handle_t codec;
static i2s_chan_handle_t output;
static TaskHandle_t task;

static esp_err_t write_register(uint8_t reg, uint8_t value) {
	const uint8_t data[] = {reg, value};
	return i2c_master_transmit(codec, data, sizeof(data), 100);
}

static esp_err_t read_register(uint8_t reg, uint8_t* value) {
	return i2c_master_transmit_receive(codec, &reg, 1, value, 1, 100);
}

esp_err_t sound_port_volume(unsigned percent) {
	if (codec == NULL || control_lock == NULL || percent > 100) {
		return ESP_ERR_INVALID_ARG;
	}
	xSemaphoreTake(control_lock, portMAX_DELAY);
	esp_err_t result = write_register(0x32, sound_gain(percent));
	if (result == ESP_OK) {
		result = write_register(0x31, percent == 0 ? 0x60 : 0);
	}
	xSemaphoreGive(control_lock);
	return result;
}

void sound_port_submit(const int16_t* stereo, size_t frames,
					   uint64_t shortfall) {
	if (task == NULL) {
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	sound_write(&sound, stereo, frames);
	sound.counters.shortfall = shortfall;
	xSemaphoreGive(lock);
}

static void run(void* context) {
	(void)context;
	int16_t block[SOUND_BLOCK * 2];
	for (;;) {
		xSemaphoreTake(lock, portMAX_DELAY);
		sound_read(&sound, block, SOUND_BLOCK);
		xSemaphoreGive(lock);
		sound_mono(block, SOUND_BLOCK);
		size_t written = 0;
		const esp_err_t result =
			i2s_channel_write(output, block, sizeof(block), &written, 1000);
		if (result != ESP_OK || written != sizeof(block)) {
			ESP_LOGE(tag, "I2S write failed: %s bytes=%zu",
					 esp_err_to_name(result), written);
			vTaskDelay(pdMS_TO_TICKS(20));
		}
	}
}

static esp_err_t configure_codec(void) {
	uint8_t high = 0, low = 0;
	esp_err_t result = read_register(0xfd, &high);
	if (result == ESP_OK) {
		result = read_register(0xfe, &low);
	}
	if (result != ESP_OK || high != 0x83 || low != 0x11) {
		ESP_LOGE(tag, "ES8311 ID %02x%02x: %s", high, low,
				 esp_err_to_name(result));
		return result == ESP_OK ? ESP_ERR_INVALID_RESPONSE : result;
	}
	result = write_register(0x00, 0x1f);
	if (result != ESP_OK) {
		return result;
	}
	vTaskDelay(pdMS_TO_TICKS(20));
	static const uint8_t registers[][2] = {
		{0x00, 0x00}, {0x00, 0x80}, {0x01, 0x3f}, {0x02, 0x00}, {0x03, 0x10},
		{0x04, 0x10}, {0x05, 0x00}, {0x06, 0x03}, {0x07, 0x00}, {0x08, 0xff},
		{0x09, 0x0c}, {0x0a, 0x0c}, {0x0d, 0x01}, {0x0e, 0x02}, {0x12, 0x00},
		{0x13, 0x10}, {0x1c, 0x6a}, {0x37, 0x18}};
	for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
		result = write_register(registers[i][0], registers[i][1]);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

esp_err_t sound_port_start(void) {
	if (task != NULL) {
		return ESP_OK;
	}
	const gpio_config_t power = {.pin_bit_mask = UINT64_C(1) << CODEC_POWER,
								 .mode = GPIO_MODE_OUTPUT};
	esp_err_t result = gpio_config(&power);
	if (result == ESP_OK) {
		result = gpio_set_level(CODEC_POWER, 1);
	}
	if (result != ESP_OK) {
		return result;
	}
	vTaskDelay(pdMS_TO_TICKS(20));
	lock = xSemaphoreCreateMutex();
	control_lock = xSemaphoreCreateMutex();
	if (lock == NULL || control_lock == NULL) {
		if (lock != NULL) {
			vSemaphoreDelete(lock);
			lock = NULL;
		}
		if (control_lock != NULL) {
			vSemaphoreDelete(control_lock);
			control_lock = NULL;
		}
		return ESP_ERR_NO_MEM;
	}
	i2c_master_bus_handle_t bus = NULL;
	result = board_i2c_start(&bus);
	const i2c_device_config_t device = {.dev_addr_length = I2C_ADDR_BIT_LEN_7,
										.device_address = CODEC_ADDRESS,
										.scl_speed_hz = 100000};
	if (result == ESP_OK) {
		result = i2c_master_bus_add_device(bus, &device, &codec);
	}
	if (result == ESP_OK) {
		result = configure_codec();
	}
	if (result == ESP_OK) {
		result = sound_port_volume(DEFAULT_VOLUME);
	}
	static const uint8_t expected[][2] = {{0x09, 0x0c},
										  {0x12, 0x00},
										  {0x13, 0x10},
										  {0x32, 191 - (100 - DEFAULT_VOLUME)}};
	for (size_t i = 0;
		 result == ESP_OK && i < sizeof(expected) / sizeof(expected[0]); i++) {
		uint8_t value = 0;
		result = read_register(expected[i][0], &value);
		ESP_LOGI(tag, "ES8311 reg%02x=%02x expected=%02x", expected[i][0],
				 value, expected[i][1]);
		if (result == ESP_OK && value != expected[i][1]) {
			result = ESP_ERR_INVALID_RESPONSE;
		}
	}
	i2s_chan_config_t channel =
		I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_AUTO, I2S_ROLE_MASTER);
	channel.dma_desc_num = 3;
	channel.dma_frame_num = SOUND_BLOCK;
	channel.auto_clear_after_cb = true;
	if (result == ESP_OK) {
		result = i2s_new_channel(&channel, &output, NULL);
	}
	i2s_std_config_t config = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(SOUND_RATE),
		.slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(
			I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
		.gpio_cfg = {.mclk = CODEC_MCLK,
					 .bclk = CODEC_SCLK,
					 .ws = CODEC_LRCK,
					 .dout = CODEC_DIN,
					 .din = I2S_GPIO_UNUSED}};
	config.clk_cfg.clk_src = I2S_CLK_SRC_XTAL;
	if (result == ESP_OK) {
		result = i2s_channel_init_std_mode(output, &config);
	}
	if (result == ESP_OK) {
		result = i2s_channel_enable(output);
	}
	if (result == ESP_OK && xTaskCreate(run, "sound", TASK_STACK, NULL,
										PRIORITY_SOUND, &task) != pdPASS) {
		result = ESP_ERR_NO_MEM;
	}
	if (result != ESP_OK) {
		if (output != NULL) {
			(void)i2s_channel_disable(output);
			(void)i2s_del_channel(output);
			output = NULL;
		}
		if (codec != NULL) {
			(void)i2c_master_bus_rm_device(codec);
			codec = NULL;
		}
		vSemaphoreDelete(lock);
		lock = NULL;
		vSemaphoreDelete(control_lock);
		control_lock = NULL;
		return result;
	}
	ESP_LOGI(
		tag,
		"ES8311 8311 at 0x18, headphones mono, 44100 Hz, 128 frames, volume %u",
		DEFAULT_VOLUME);
	return ESP_OK;
}
