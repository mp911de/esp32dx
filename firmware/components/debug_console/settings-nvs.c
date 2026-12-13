#include <stdio.h>
#include <string.h>

#include "nvs.h"
#include "nvs_flash.h"
#include "settings.h"

static const char* const SPEEDS[] = {"default", "16mhz", "33mhz", "40mhz"};

esp_err_t console_settings_load(const char* path, ConsoleSettings* settings) {
	(void)path;
	esp_err_t result = nvs_flash_init();
	if (result != ESP_OK) {
		return result;
	}
	nvs_handle_t handle = 0;
	result = nvs_open("guest", NVS_READONLY, &handle);
	if (result == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_OK;
	}
	if (result != ESP_OK) {
		return result;
	}
	uint8_t values[5] = {0, 0, 0, 1, CONSOLE_COUNTDOWN_S};
	size_t length = sizeof(values);
	result = nvs_get_blob(handle, "settings", values, &length);
	nvs_close(handle);
	if (result == ESP_ERR_NVS_NOT_FOUND) {
		return ESP_OK;
	}
	if (result != ESP_OK) {
		return result;
	}
	if ((length != 3 && length != sizeof(values)) ||
		values[0] >= sizeof(SPEEDS) / sizeof(SPEEDS[0]) || values[1] > 1 ||
		values[2] > 1 || values[3] > 1 || values[4] < 1 ||
		values[4] > CONSOLE_COUNTDOWN_MAX_S) {
		return ESP_ERR_INVALID_STATE;
	}
	(void)snprintf(settings->speed, sizeof(settings->speed), "%s",
				   SPEEDS[values[0]]);
	settings->fpu = values[1] != 0;
	settings->safe = values[2] != 0;
	settings->skip_preboot = values[3] == 0;
	settings->countdown_s = values[4];
	return ESP_OK;
}

esp_err_t console_settings_save(const char* path,
								const ConsoleSettings* settings) {
	(void)path;
	uint8_t values[5] = {0, settings->fpu, settings->safe,
						 !settings->skip_preboot,
						 (uint8_t)settings->countdown_s};
	for (size_t i = 0; i < sizeof(SPEEDS) / sizeof(SPEEDS[0]); i++) {
		if (strcmp(settings->speed, SPEEDS[i]) == 0) {
			values[0] = (uint8_t)i;
		}
	}
	nvs_handle_t handle = 0;
	esp_err_t result = nvs_open("guest", NVS_READWRITE, &handle);
	if (result != ESP_OK) {
		return result;
	}
	result = nvs_set_blob(handle, "settings", values, sizeof(values));
	if (result == ESP_OK) {
		result = nvs_commit(handle);
	}
	nvs_close(handle);
	return result;
}

esp_err_t console_settings_forget(const char* path) {
	(void)path;
	nvs_handle_t handle = 0;
	esp_err_t result = nvs_open("guest", NVS_READWRITE, &handle);
	if (result != ESP_OK) {
		return result;
	}
	result = nvs_erase_all(handle);
	if (result == ESP_OK) {
		result = nvs_commit(handle);
	}
	nvs_close(handle);
	return result;
}
