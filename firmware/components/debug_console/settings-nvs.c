#include <stdio.h>

#include "nvs-store.h"
#include "nvs.h"
#include "settings.h"

static const char* const STORE = "guest";
static const char* const SETTINGS = "settings";

esp_err_t console_settings_load(const char* path, ConsoleSettings* settings) {
	(void)path;
	uint8_t values[5] = {0, 0, 0, 1, CONSOLE_COUNTDOWN_S};
	size_t length = sizeof(values);
	esp_err_t result = nvs_store_get(STORE, SETTINGS, values, &length);
	if (result == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_OK;
	}
	if (result != ESP_OK) {
		return result;
	}
	if ((length != 3 && length != sizeof(values)) || values[1] > 1 ||
		values[2] > 1 || values[3] > 1 || values[4] < 1 ||
		values[4] > CONSOLE_COUNTDOWN_MAX_S) {
		return ESP_ERR_INVALID_STATE;
	}
	settings->fpu = values[1] != 0;
	settings->safe = values[2] != 0;
	settings->skip_preboot = values[3] == 0;
	settings->countdown_s = values[4];
	return ESP_OK;
}

esp_err_t console_settings_save(const char* path,
								const ConsoleSettings* settings) {
	(void)path;
	const uint8_t values[5] = {0, settings->fpu, settings->safe,
							   !settings->skip_preboot,
							   (uint8_t)settings->countdown_s};
	return nvs_store_set(STORE, SETTINGS, values, sizeof(values));
}

esp_err_t console_settings_forget(const char* path) {
	(void)path;
	return nvs_store_erase(STORE, SETTINGS);
}
