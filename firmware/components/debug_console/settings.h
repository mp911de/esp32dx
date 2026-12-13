#pragma once

#include "debug-console.h"

esp_err_t console_settings_load(const char* path, ConsoleSettings* settings);
esp_err_t console_settings_save(const char* path,
								const ConsoleSettings* settings);
esp_err_t console_settings_forget(const char* path);
bool console_settings_valid(const ConsoleSettings* value);
