#include "board-i2c.h"
#include "debug-console.h"
#include "driver/gpio.h"
#include "es8311-output.h"
#include "es8311-volume.h"
#include "es8311_codec.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "i2s-output.h"
#include "playback.h"
#include "port-sound.h"

enum {
	CODEC_POWER = 6,
	RESET = 0x00,
	RESET_ALL = 0x1f,
	MACHINE_OFF = 0x00,
	MACHINE_ON = 0x80,
	MACHINE_STATE = 0xfc,
	MACHINE_RUNNING = 0x70,
	MACHINE_STATE_MASK = 0x70,
	RESET_MS = 20,
	POWER_UP_LIMIT_MS = 500,
	POWER_UP_POLL_MS = 10,
	DAC_POWER = 0x12,
	POWER_UP_B = 0x0b,
	POWER_UP_C = 0x0c,
	ANALOG_POWER = 0x0d,
	ANALOG_OFF_VMID_ON = 0xfa,
	ANALOG_OFF_VMID_OFF = 0xfc,
	DAC_POWER_OFF = 0x02,
	SHUTDOWN_RAMP_MS = 32,
	SHUTDOWN_VMID_MS = 300,
	ANALOG_NORMAL = 0x02,
	ANALOG_BIAS = 0x10,
	ANALOG_LEVEL = 0x11,
	HEADPHONE_DRIVE = 0x13,
	HEADPHONE_DRIVE_ON = 0x10,
	MICROPHONE_POWER = 0x0e,
	MICROPHONE_POWER_OFF = 0x6a,
	MICROPHONE_INPUT = 0x14,
	MICROPHONE_VOLUME = 0x17,
	DAC_MUTE = 0x31,
	DAC_MUTE_ON = 0x60,
	DAC_MUTE_OFF = 0x00,
	MUTE_AFTER_BLOCKS = PCM_RATE / SOUND_BLOCK,
	DAC_VOLUME = 0x32,
	DAC_RAMP = 0x37,
	RAMP_QUARTER_DB_PER_4_FRAMES = 0x18
};

static const char* const tag = "sound";
static const audio_codec_if_t* codec_if;
static esp_codec_dev_handle_t codec;
static Es8311Volume gain;

static unsigned output_level(void) {
	const Levels levels = console_settings().levels;
	return levels.muted ? 0U : levels.volume;
}

static bool write_gain(uint8_t value) {
	return esp_codec_dev_write_reg(codec, DAC_VOLUME, value) ==
		   ESP_CODEC_DEV_OK;
}

static void update_volume(void) {
	const unsigned level = output_level();
	const bool retry = gain.retry_blocks && gain.requested == level;
	if (!es8311_apply_volume(&gain, level, write_gain) && !retry) {
		ESP_LOGE(tag, "Volume level %u failed", level);
	}
}

static void mute_silence(const int16_t* stereo, size_t frames) {
	static bool muted = true;
	static unsigned silent_blocks;
	silent_blocks = playback_is_silent(stereo, frames) ? silent_blocks + 1 : 0;
	const bool wanted =
		silent_blocks >= MUTE_AFTER_BLOCKS || (muted && silent_blocks != 0);
	if (wanted == muted) {
		return;
	}
	if (esp_codec_dev_write_reg(codec, DAC_MUTE,
								wanted ? DAC_MUTE_ON : DAC_MUTE_OFF) !=
		ESP_CODEC_DEV_OK) {
		ESP_LOGE(tag, "Mute %d failed", wanted);
		return;
	}
	muted = wanted;
}

esp_err_t es8311_output_write(int16_t* stereo, size_t frames) {
	update_volume();
	mute_silence(stereo, frames);
	return esp_codec_dev_write(codec, stereo,
							   (int)(frames * PCM_FRAME_BYTES)) ==
				   ESP_CODEC_DEV_OK
			   ? ESP_OK
			   : ESP_FAIL;
}

static const audio_codec_ctrl_if_t* registers_bus;
static bool already_running;
static bool start_finished;

static bool bus_is_open(const audio_codec_ctrl_if_t* self) {
	(void)self;
	return registers_bus->is_open(registers_bus);
}

static int bus_read(const audio_codec_ctrl_if_t* self, int reg, int reg_len,
					void* data, int data_len) {
	(void)self;
	return registers_bus->read_reg(registers_bus, reg, reg_len, data, data_len);
}

static int bus_write_quiet_start(const audio_codec_ctrl_if_t* self, int reg,
								 int reg_len, void* data, int data_len) {
	(void)self;
	uint8_t value = *(const uint8_t*)data;
	if (already_running && !start_finished && reg != DAC_MUTE &&
		reg != DAC_VOLUME) {
		return ESP_CODEC_DEV_OK;
	}
	switch (reg) {
		case RESET:
			if (!start_finished) {
				return ESP_CODEC_DEV_OK;
			}
			break;
		case MICROPHONE_POWER:
			value = MICROPHONE_POWER_OFF;
			break;
		case MICROPHONE_INPUT:
		case MICROPHONE_VOLUME:
		case POWER_UP_B:
			value = 0x00;
			break;
		case POWER_UP_C:
			value = 0x20;
			break;
		case ANALOG_BIAS:
			value = 0x13;
			break;
		case ANALOG_LEVEL:
			value = 0x7c;
			break;
		case DAC_MUTE:
			value = start_finished ? value : DAC_MUTE_ON;
			break;
		case ANALOG_POWER:
			if (value == ANALOG_OFF_VMID_ON) {
				return ESP_CODEC_DEV_OK;
			}
			break;
		default:
			break;
	}
	return registers_bus->write_reg(registers_bus, reg, reg_len, &value,
									data_len);
}

static int bus_info(const audio_codec_ctrl_if_t* self,
					audio_codec_ctrl_info_t* info) {
	(void)self;
	return registers_bus->get_info(registers_bus, info);
}

static const audio_codec_ctrl_if_t quiet_start = {
	.is_open = bus_is_open,
	.read_reg = bus_read,
	.write_reg = bus_write_quiet_start,
	.get_info = bus_info};

static esp_err_t set_register(uint8_t reg, uint8_t wanted) {
	int value = -1;
	if (esp_codec_dev_write_reg(codec, reg, wanted) != ESP_CODEC_DEV_OK ||
		esp_codec_dev_read_reg(codec, reg, &value) != ESP_CODEC_DEV_OK ||
		value != wanted) {
		ESP_LOGE(tag, "ES8311 reg%02x=%02x expected=%02x", reg, value, wanted);
		return ESP_ERR_INVALID_RESPONSE;
	}
	return ESP_OK;
}

static bool write_bus(uint8_t reg, uint8_t value) {
	return registers_bus->write_reg(registers_bus, reg, 1, &value, 1) ==
		   ESP_CODEC_DEV_OK;
}

static uint8_t read_bus(uint8_t reg) {
	uint8_t value = 0;
	return registers_bus->read_reg(registers_bus, reg, 1, &value, 1) ==
				   ESP_CODEC_DEV_OK
			   ? value
			   : 0xff;
}

static bool powered_up(void) {
	return (read_bus(MACHINE_STATE) & MACHINE_STATE_MASK) == MACHINE_RUNNING &&
		   read_bus(ANALOG_POWER) == ANALOG_NORMAL;
}

static esp_err_t power_up(void) {
	if (!already_running && !write_bus(RESET, MACHINE_ON)) {
		return ESP_FAIL;
	}
	int waited = 0;
	while (!powered_up() && waited < POWER_UP_LIMIT_MS) {
		vTaskDelay(pdMS_TO_TICKS(POWER_UP_POLL_MS));
		waited += POWER_UP_POLL_MS;
	}
	if (!powered_up()) {
		ESP_LOGE(tag, "ES8311 power-up unfinished: state=%02x reg0d=%02x",
				 read_bus(MACHINE_STATE), read_bus(ANALOG_POWER));
		return ESP_ERR_TIMEOUT;
	}
	gain = (Es8311Volume){.requested = output_level()};
	const esp_err_t result =
		set_register(DAC_VOLUME, es8311_volume_register(gain.requested));
	start_finished = result == ESP_OK;
	return result;
}

static bool codec_is_running(void) {
	static const uint8_t running[][2] = {
		{DAC_POWER, 0x00},
		{ANALOG_BIAS, 0x13},
		{ANALOG_LEVEL, 0x7c},
		{POWER_UP_C, 0x20},
		{HEADPHONE_DRIVE, HEADPHONE_DRIVE_ON},
		{DAC_RAMP, RAMP_QUARTER_DB_PER_4_FRAMES}};
	for (size_t i = 0; i < sizeof(running) / sizeof(running[0]); i++) {
		if (read_bus(running[i][0]) != running[i][1]) {
			return false;
		}
	}
	return powered_up();
}

static esp_err_t mute_before_clocks(void) {
	i2c_master_bus_handle_t bus = NULL;
	const esp_err_t result = board_i2c_start(&bus);
	if (result != ESP_OK) {
		return result;
	}
	audio_codec_i2c_cfg_t control = {.addr = ES8311_CODEC_DEFAULT_ADDR,
									 .bus_handle = bus};
	registers_bus = audio_codec_new_i2c_ctrl(&control);
	if (registers_bus == NULL) {
		return ESP_ERR_NO_MEM;
	}
	already_running = codec_is_running();
	return write_bus(DAC_MUTE, DAC_MUTE_ON) &&
				   write_bus(DAC_VOLUME, es8311_volume_register(0))
			   ? ESP_OK
			   : ESP_FAIL;
}

static esp_err_t start_codec(void) {
	if (!already_running) {
		if (!write_bus(RESET, MACHINE_OFF)) {
			return ESP_FAIL;
		}
		vTaskDelay(pdMS_TO_TICKS(RESET_MS));
		if (!write_bus(RESET, RESET_ALL)) {
			return ESP_FAIL;
		}
	}
	es8311_codec_cfg_t chip = {.ctrl_if = &quiet_start,
							   .codec_mode = ESP_CODEC_DEV_WORK_MODE_DAC,
							   .pa_pin = -1,
							   .use_mclk = true,
							   .no_dac_ref = true};
	codec_if = es8311_codec_new(&chip);
	esp_codec_dev_cfg_t device = {.dev_type = ESP_CODEC_DEV_TYPE_OUT,
								  .codec_if = codec_if,
								  .data_if = i2s_output_interface()};
	if (codec_if == NULL) {
		return ESP_FAIL;
	}
	codec = esp_codec_dev_new(&device);
	esp_codec_dev_sample_info_t format = {.bits_per_sample = 16,
										  .channel = PCM_CHANNELS,
										  .sample_rate = PCM_RATE};
	if (codec == NULL ||
		esp_codec_dev_open(codec, &format) != ESP_CODEC_DEV_OK) {
		return ESP_FAIL;
	}
	const uint8_t registers[][2] = {{POWER_UP_C, 0x20},
									{ANALOG_BIAS, 0x13},
									{ANALOG_LEVEL, 0x7c},
									{HEADPHONE_DRIVE, HEADPHONE_DRIVE_ON},
									{MICROPHONE_POWER, MICROPHONE_POWER_OFF},
									{MICROPHONE_INPUT, 0x00},
									{MICROPHONE_VOLUME, 0x00},
									{DAC_RAMP, RAMP_QUARTER_DB_PER_4_FRAMES},
									{DAC_MUTE, DAC_MUTE_ON},
									{DAC_VOLUME, es8311_volume_register(0)}};
	for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
		const esp_err_t set = set_register(registers[i][0], registers[i][1]);
		if (set != ESP_OK) {
			return set;
		}
	}
	return power_up();
}

static void quiet_before_reset(void) {
	if (registers_bus == NULL) {
		return;
	}
	(void)write_bus(DAC_MUTE, DAC_MUTE_ON);
	(void)write_bus(DAC_VOLUME, es8311_volume_register(0));
	vTaskDelay(pdMS_TO_TICKS(SHUTDOWN_RAMP_MS));
	(void)write_bus(DAC_POWER, DAC_POWER_OFF);
	(void)write_bus(ANALOG_POWER, ANALOG_OFF_VMID_ON);
	(void)write_bus(ANALOG_POWER, ANALOG_OFF_VMID_OFF);
	vTaskDelay(pdMS_TO_TICKS(SHUTDOWN_VMID_MS));
}

esp_err_t es8311_output_start(void) {
	const gpio_config_t power = {.pin_bit_mask = UINT64_C(1) << CODEC_POWER,
								 .mode = GPIO_MODE_OUTPUT};
	esp_err_t result = gpio_set_level(CODEC_POWER, 1);
	if (result == ESP_OK) {
		result = gpio_config(&power);
	}
	if (result != ESP_OK) {
		return result;
	}
	vTaskDelay(pdMS_TO_TICKS(20));
	result = mute_before_clocks();
	if (result == ESP_OK) {
		result = i2s_output_start();
	}
	if (result == ESP_OK) {
		result = start_codec();
	}
	return result == ESP_OK ? esp_register_shutdown_handler(quiet_before_reset)
							: result;
}

void es8311_output_close(void) {
	if (codec) {
		esp_codec_dev_delete(codec);
		codec = NULL;
	}
	if (codec_if) {
		audio_codec_delete_codec_if(codec_if);
		codec_if = NULL;
	}
	i2s_output_close();
	if (registers_bus) {
		audio_codec_delete_ctrl_if(registers_bus);
		registers_bus = NULL;
	}
	already_running = false;
	start_finished = false;
}
