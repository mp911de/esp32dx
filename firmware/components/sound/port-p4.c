#include "debug-console.h"
#include "es8311-output.h"
#include "es8311-volume.h"
#include "esp_log.h"
#include "feedback.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "playback.h"
#include "port-sound.h"
#include "priority.h"
#include "task-stacks.h"

static const char* const tag = "sound";
static Playback sound;
static SemaphoreHandle_t lock;
static SoundFinish* finish_block;

void sound_queue_audio(const int16_t* stereo, size_t frames) {
	xSemaphoreTake(lock, portMAX_DELAY);
	playback_enqueue(&sound, stereo, frames);
	xSemaphoreGive(lock);
}

static void finish_blocks(int16_t* block) {
	for (int i = 0; i < SOUND_FINISH_BLOCKS; i++) {
		xSemaphoreTake(lock, portMAX_DELAY);
		const bool taken = playback_take_unfinished(&sound, block, SOUND_BLOCK);
		xSemaphoreGive(lock);
		if (!taken) {
			return;
		}
		finish_block(block, SOUND_BLOCK);
		xSemaphoreTake(lock, portMAX_DELAY);
		playback_finish(&sound, block, SOUND_BLOCK);
		xSemaphoreGive(lock);
	}
}

static void play_audio(void* context) {
	(void)context;
	int16_t block[SOUND_BLOCK * 2];
	for (;;) {
		finish_blocks(block);
		xSemaphoreTake(lock, portMAX_DELAY);
		playback_render(&sound, block, SOUND_BLOCK);
		xSemaphoreGive(lock);
		playback_downmix_mono(block, SOUND_BLOCK);
		feedback_render(block, SOUND_BLOCK);
		if (es8311_output_write(block, SOUND_BLOCK) != ESP_OK) {
			ESP_LOGE(tag, "Sound output failed");
			vTaskDelay(pdMS_TO_TICKS(20));
		}
	}
}

esp_err_t sound_port_start(SoundFinish* finish) {
	finish_block = finish;
	feedback_load();
	lock = xSemaphoreCreateMutex();
	if (lock == NULL) {
		return ESP_ERR_NO_MEM;
	}
	esp_err_t result = es8311_output_start();
	if (result == ESP_OK &&
		xTaskCreatePinnedToCore(play_audio, "sound", STACK_SOUND, NULL,
								PRIORITY_SOUND, NULL, CORE_DEVICES) != pdPASS) {
		result = ESP_ERR_NO_MEM;
	}
	if (result != ESP_OK) {
		es8311_output_close();
		vSemaphoreDelete(lock);
		lock = NULL;
		return result;
	}
	const Levels levels = console_settings().levels;
	ESP_LOGI(tag,
			 "ES8311, headphones mono, %d Hz, %d frames, volume %u of %d%s, "
			 "microphone off",
			 PCM_RATE, SOUND_BLOCK, levels.volume, SOUND_LEVELS,
			 levels.muted ? " muted" : "");
	return ESP_OK;
}
