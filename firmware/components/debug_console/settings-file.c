#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "settings.h"
#include "storage-io.h"

enum { PATH = 768 };

esp_err_t console_settings_load(const char* path, ConsoleSettings* settings) {
	if (path == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	FILE* file = fopen(path, "r");
	if (file == NULL) {
		return errno == ENOENT ? ESP_OK : ESP_FAIL;
	}
	ConsoleSettings value = {.countdown_s = CONSOLE_COUNTDOWN_S};
	unsigned fpu = 0;
	unsigned safe = 0;
	unsigned shown = 1;
	char record[96];
	const size_t length = fread(record, 1, sizeof(record) - 1, file);
	record[length] = '\0';
	const int fields =
		sscanf(record, "speed=%7s\nfpu=%u\nsafe=%u\npreboot=%u\ncountdown=%u",
			   value.speed, &fpu, &safe, &shown, &value.countdown_s);
	const bool closed = fclose(file) == 0;
	if ((fields != 3 && fields != 5) || !closed || fpu > 1 || safe > 1 ||
		shown > 1 || value.countdown_s < 1 || !console_settings_valid(&value)) {
		return ESP_ERR_INVALID_STATE;
	}
	value.fpu = fpu != 0;
	value.safe = safe != 0;
	value.skip_preboot = shown == 0;
	*settings = value;
	return ESP_OK;
}

esp_err_t console_settings_save(const char* path,
								const ConsoleSettings* settings) {
	char pending[PATH];
	if (path == NULL || snprintf(pending, sizeof(pending), "%s.tmp", path) >=
							(int)sizeof(pending)) {
		return ESP_ERR_INVALID_ARG;
	}
	FILE* file = fopen(pending, "w");
	if (file == NULL) {
		return ESP_FAIL;
	}
	char record[96];
	const int length = snprintf(
		record, sizeof(record),
		"speed=%s\nfpu=%u\nsafe=%u\npreboot=%u\ncountdown=%u\n",
		settings->speed, (unsigned)settings->fpu, (unsigned)settings->safe,
		(unsigned)!settings->skip_preboot, settings->countdown_s);
	bool saved = length > 0 && (size_t)length < sizeof(record) &&
				 fwrite(record, 1, (size_t)length, file) == (size_t)length;
	saved = fflush(file) == 0 && saved;
	storage_lock();
	saved = fsync(fileno(file)) == 0 && saved;
	storage_unlock();
	saved = fclose(file) == 0 && saved;
	if (!saved || rename(pending, path) != 0) {
		(void)unlink(pending);
		return ESP_FAIL;
	}
	return ESP_OK;
}

esp_err_t console_settings_forget(const char* path) {
	if (path == NULL) {
		return ESP_ERR_INVALID_ARG;
	}
	return unlink(path) == 0 || errno == ENOENT ? ESP_OK : ESP_FAIL;
}
