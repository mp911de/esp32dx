#pragma once

#include "levels.h"
#include "service.h"

enum { CONSOLE_COUNTDOWN_S = 1, CONSOLE_COUNTDOWN_MAX_S = 60 };

typedef struct {
	bool fpu;
	bool safe;
	bool skip_preboot;
	unsigned countdown_s;
	Levels levels;
} ConsoleSettings;

typedef struct {
	const char* settings_path;
	const char* storage_root;
	void (*status)(void* context);
	void (*display)(void* context);
	void (*usb)(void* context);
	void (*reboot)(void* context, bool force);
	bool (*eject)(void);
	void (*record)(const char* storage_root, bool on);
	void* context;
} ConsoleConfig;

esp_err_t console_init(const ConsoleConfig* config);
ConsoleSettings console_settings(void);
esp_err_t console_settings_put(const ConsoleSettings* value);
void console_levels_press(InputMediaKey key);
esp_err_t console_levels_save(void);
const ServiceSystem* console_bind(const ServiceSystem* system);
void console_execute(const char* line);
esp_err_t console_usb_start(void);
