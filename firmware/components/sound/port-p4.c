#include <stdatomic.h>
#include <stdio.h>

#include "board-i2c.h"
#include "config.h"
#include "driver/gpio.h"
#include "driver/i2s_std.h"
#include "es8311_codec.h"
#include "esp_attr.h"
#include "esp_codec_dev.h"
#include "esp_codec_dev_defaults.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "port-sound.h"
#include "priority.h"
#include "task-stacks.h"

enum {
	CODEC_POWER = 6,
	CODEC_MCLK = 13,
	CODEC_SCLK = 12,
	CODEC_LRCK = 10,
	CODEC_DIN = 9,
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
	MUTE_AFTER_BLOCKS = SOUND_RATE / SOUND_BLOCK,
	DAC_VOLUME = 0x32,
	DAC_RAMP = 0x37,
	RAMP_QUARTER_DB_PER_4_FRAMES = 0x18,
	SILENCE_FIRST_MS = 50,
	OUTPUT_TIMEOUT_MS = 1000,
};

static const char* const tag = "sound";
static Sound sound;
static SemaphoreHandle_t lock;
static esp_codec_dev_handle_t codec;
static i2s_chan_handle_t output;
static atomic_uint volume = START_VOLUME;
static atomic_uint feedback_request;

EXT_RAM_BSS_ATTR static uint8_t brightness_pcm[12288];
EXT_RAM_BSS_ATTR static uint8_t volume_pcm[20480];
static size_t brightness_pcm_length;
static size_t volume_pcm_length;

static size_t load_sample(const char* path, uint8_t* pcm, size_t capacity) {
	FILE* file = fopen(path, "rb");
	if (file == NULL) {
		ESP_LOGW(tag, "Missing %s", path);
		return 0;
	}
	size_t size = fread(pcm, 1, capacity, file);
	if ((size == capacity && fgetc(file) != EOF) || ferror(file) ||
		size % 2 != 0 || size == 0) {
		ESP_LOGW(tag, "Invalid %s", path);
		size = 0;
	}
	(void)fclose(file);
	return size;
}

void sound_port_submit(const int16_t* stereo, size_t frames) {
	xSemaphoreTake(lock, portMAX_DELAY);
	sound_write(&sound, stereo, frames);
	xSemaphoreGive(lock);
}

void sound_port_volume(unsigned level) { atomic_store(&volume, level); }

static void update_volume(void) {
	static unsigned applied = START_VOLUME;
	const unsigned level = atomic_load(&volume);
	if (level == applied) {
		return;
	}
	applied = level;
	if (esp_codec_dev_write_reg(codec, DAC_VOLUME, sound_gain(level)) !=
		ESP_CODEC_DEV_OK) {
		ESP_LOGE(tag, "Volume level %u failed", level);
	}
}

void sound_port_feedback(SoundFeedback feedback) {
	atomic_fetch_or(&feedback_request, 1U << feedback);
}

static void play_feedback(int16_t* stereo, size_t frames) {
	static SoundVoice voices[SOUND_VOICES];
	const unsigned wanted = atomic_exchange(&feedback_request, 0);
	if ((wanted & (1U << SOUND_FEEDBACK_BRIGHTNESS)) != 0) {
		sound_play(voices, brightness_pcm, brightness_pcm_length);
	}
	if ((wanted & (1U << SOUND_FEEDBACK_VOLUME)) != 0) {
		sound_play(voices, volume_pcm, volume_pcm_length);
	}
	sound_mix(voices, stereo, frames);
}

static void mute_silence(const int16_t* stereo, size_t frames) {
	static bool muted = true;
	static unsigned silent_blocks;
	silent_blocks = sound_silent(stereo, frames) ? silent_blocks + 1 : 0;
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

static void run(void* context) {
	(void)context;
	int16_t block[SOUND_BLOCK * 2];
	for (;;) {
		update_volume();
		xSemaphoreTake(lock, portMAX_DELAY);
		sound_read(&sound, block, SOUND_BLOCK);
		xSemaphoreGive(lock);
		sound_mono(block, SOUND_BLOCK);
		play_feedback(block, SOUND_BLOCK);
		mute_silence(block, SOUND_BLOCK);
		if (esp_codec_dev_write(codec, block, sizeof(block)) !=
			ESP_CODEC_DEV_OK) {
			ESP_LOGE(tag, "Sound output failed");
			vTaskDelay(pdMS_TO_TICKS(20));
		}
	}
}

static esp_err_t start_output(void) {
	i2s_chan_config_t channel =
		I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	channel.dma_desc_num = 3;
	channel.dma_frame_num = SOUND_BLOCK;
	channel.auto_clear_after_cb = true;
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
	esp_err_t result = i2s_new_channel(&channel, &output, NULL);
	if (result == ESP_OK) {
		result = i2s_channel_init_std_mode(output, &config);
	}
	if (result == ESP_OK) {
		result = i2s_channel_enable(output);
	}
	return result;
}

static bool output_is_open(const audio_codec_data_if_t* self) {
	(void)self;
	return output != NULL;
}

static int write_output(const audio_codec_data_if_t* self, uint8_t* data,
						int size) {
	(void)self;
	size_t written = 0;
	const esp_err_t result = i2s_channel_write(output, data, (size_t)size,
											   &written, OUTPUT_TIMEOUT_MS);
	return result == ESP_OK && written == (size_t)size
			   ? ESP_CODEC_DEV_OK
			   : ESP_CODEC_DEV_WRITE_FAIL;
}

static const audio_codec_data_if_t running_output = {.is_open = output_is_open,
													 .write = write_output};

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

static esp_err_t send_silence(void) {
	const int16_t silence[SOUND_BLOCK * 2] = {0};
	for (int frames = 0; frames < SOUND_RATE * SILENCE_FIRST_MS / 1000;
		 frames += SOUND_BLOCK) {
		size_t written = 0;
		const esp_err_t result = i2s_channel_write(
			output, silence, sizeof(silence), &written, OUTPUT_TIMEOUT_MS);
		if (result != ESP_OK) {
			return result;
		}
	}
	return ESP_OK;
}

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
	const esp_err_t result = set_register(DAC_VOLUME, sound_gain(START_VOLUME));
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
				   write_bus(DAC_VOLUME, sound_gain(0))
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
	esp_codec_dev_cfg_t device = {.dev_type = ESP_CODEC_DEV_TYPE_OUT,
								  .codec_if = es8311_codec_new(&chip),
								  .data_if = &running_output};
	if (device.codec_if == NULL) {
		return ESP_FAIL;
	}
	codec = esp_codec_dev_new(&device);
	esp_codec_dev_sample_info_t format = {
		.bits_per_sample = 16, .channel = 2, .sample_rate = SOUND_RATE};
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
									{DAC_VOLUME, sound_gain(0)}};
	for (size_t i = 0; i < sizeof(registers) / sizeof(registers[0]); i++) {
		const esp_err_t set = set_register(registers[i][0], registers[i][1]);
		if (set != ESP_OK) {
			return set;
		}
	}
	return power_up();
}

esp_err_t sound_port_start(void) {
	brightness_pcm_length = load_sample("/resources/brightness.pcm",
										brightness_pcm, sizeof(brightness_pcm));
	volume_pcm_length =
		load_sample("/resources/volume.pcm", volume_pcm, sizeof(volume_pcm));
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
	lock = xSemaphoreCreateMutex();
	if (lock == NULL) {
		return ESP_ERR_NO_MEM;
	}
	result = mute_before_clocks();
	if (result == ESP_OK) {
		result = start_output();
	}
	if (result == ESP_OK) {
		result = send_silence();
	}
	if (result == ESP_OK) {
		result = start_codec();
	}
	if (result == ESP_OK &&
		xTaskCreatePinnedToCore(run, "sound", STACK_SOUND, NULL, PRIORITY_SOUND,
								NULL, CORE_DEVICES) != pdPASS) {
		result = ESP_ERR_NO_MEM;
	}
	if (result != ESP_OK) {
		if (codec != NULL) {
			(void)esp_codec_dev_close(codec);
			esp_codec_dev_delete(codec);
			codec = NULL;
		}
		if (output != NULL) {
			(void)i2s_channel_disable(output);
			(void)i2s_del_channel(output);
			output = NULL;
		}
		vSemaphoreDelete(lock);
		lock = NULL;
		return result;
	}
	ESP_LOGI(tag,
			 "ES8311, headphones mono, %d Hz, %d frames, volume %d of %d, "
			 "microphone off",
			 SOUND_RATE, SOUND_BLOCK, START_VOLUME, SOUND_LEVELS);
	return ESP_OK;
}
