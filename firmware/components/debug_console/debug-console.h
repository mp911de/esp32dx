#pragma once

#include "service.h"

enum { CONSOLE_COUNTDOWN_S = 1, CONSOLE_COUNTDOWN_MAX_S = 60 };

typedef struct {
	char speed[8];
	bool fpu;
	bool safe;
	bool skip_preboot;
	unsigned countdown_s;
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

const char* console_speed_label(const char* speed);
esp_err_t console_init(const ConsoleConfig* config);
ConsoleSettings console_settings(void);
esp_err_t console_settings_put(const ConsoleSettings* value);
const ServiceSystem* console_bind(const ServiceSystem* system);
void console_execute(const char* line);
esp_err_t console_usb_start(void);
