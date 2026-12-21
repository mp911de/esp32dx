#include "i2s-output.h"

#include "driver/i2s_std.h"
#include "playback.h"

enum {
	CODEC_MCLK = 13,
	CODEC_SCLK = 12,
	CODEC_LRCK = 10,
	CODEC_DIN = 9,
	SILENCE_FIRST_MS = 50,
	OUTPUT_TIMEOUT_MS = 1000,
};

static i2s_chan_handle_t output;

static esp_err_t start_clocks(void) {
	i2s_chan_config_t channel =
		I2S_CHANNEL_DEFAULT_CONFIG(I2S_NUM_0, I2S_ROLE_MASTER);
	channel.dma_desc_num = 3;
	channel.dma_frame_num = SOUND_BLOCK;
	channel.auto_clear_after_cb = true;
	i2s_std_config_t config = {
		.clk_cfg = I2S_STD_CLK_DEFAULT_CONFIG(PCM_RATE),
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

const audio_codec_data_if_t* i2s_output_interface(void) {
	return &running_output;
}

esp_err_t i2s_output_start(void) {
	esp_err_t result = start_clocks();
	if (result != ESP_OK) {
		return result;
	}
	const int16_t silence[SOUND_BLOCK * 2] = {0};
	for (int frames = 0; frames < PCM_RATE * SILENCE_FIRST_MS / 1000;
		 frames += SOUND_BLOCK) {
		size_t written = 0;
		result = i2s_channel_write(output, silence, sizeof(silence), &written,
								   OUTPUT_TIMEOUT_MS);
		if (result != ESP_OK) {
			return result;
		}
		if (written != sizeof(silence)) {
			return ESP_ERR_INVALID_SIZE;
		}
	}
	return ESP_OK;
}

void i2s_output_close(void) {
	if (output != NULL) {
		(void)i2s_channel_disable(output);
		(void)i2s_del_channel(output);
		output = NULL;
	}
}
