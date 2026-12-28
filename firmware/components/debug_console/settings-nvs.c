#include <stdio.h>

#include "nvs-store.h"
#include "nvs.h"
#include "settings.h"

static const char* const STORE = "guest";
static const char* const SETTINGS = "settings";

enum { WITHOUT_COUNTDOWN = 3, WITHOUT_LEVELS = 5, WITH_LEVELS = 8 };

static bool level_valid(uint8_t level) {
	return level >= 1 && level <= LEVELS_MAX;
}

esp_err_t console_settings_load(const char* path, ConsoleSettings* settings) {
	(void)path;
	uint8_t values[WITH_LEVELS] = {0, 0, 0, 1, CONSOLE_COUNTDOWN_S};
	size_t length = sizeof(values);
	esp_err_t result = nvs_store_get(STORE, SETTINGS, values, &length);
	if (result == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_OK;
	}
	if (result != ESP_OK) {
		return result;
	}
	if ((length != WITHOUT_COUNTDOWN && length != WITHOUT_LEVELS &&
		 length != WITH_LEVELS) ||
		values[1] > 1 || values[2] > 1 || values[3] > 1 || values[4] < 1 ||
		values[4] > CONSOLE_COUNTDOWN_MAX_S) {
		return ESP_ERR_INVALID_STATE;
	}
	settings->fpu = values[1] != 0;
	settings->safe = values[2] != 0;
	settings->skip_preboot = values[3] == 0;
	settings->countdown_s = values[4];
	if (length == WITH_LEVELS && level_valid(values[5]) &&
		level_valid(values[6]) && values[7] <= 1) {
		settings->levels = (Levels){.brightness = values[5],
									.volume = values[6],
									.muted = values[7] != 0};
	}
	return ESP_OK;
}

esp_err_t console_settings_save(const char* path,
								const ConsoleSettings* settings) {
	(void)path;
	const uint8_t values[WITH_LEVELS] = {0,
										 settings->fpu,
										 settings->safe,
										 !settings->skip_preboot,
										 (uint8_t)settings->countdown_s,
										 (uint8_t)settings->levels.brightness,
										 (uint8_t)settings->levels.volume,
										 settings->levels.muted};
	return nvs_store_set(STORE, SETTINGS, values, sizeof(values));
}

esp_err_t console_settings_forget(const char* path) {
	(void)path;
	return nvs_store_erase(STORE, SETTINGS);
}
