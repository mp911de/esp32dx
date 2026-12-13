#include "debug-console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "settings.h"

enum { LINE = 256, PATH = 768 };

static const char* const AT_GUEST_RESET = "at the next Guest reset";

typedef void Command(const char* argument);

static const ConsoleSettings defaults = {.speed = "default",
										 .countdown_s = CONSOLE_COUNTDOWN_S};
static ConsoleSettings settings;
static ConsoleConfig configuration;
static const ServiceSystem* guest;
static ServiceSystem wrapped;
static SemaphoreHandle_t lock;
static TickType_t boot_tick;

bool console_settings_valid(const ConsoleSettings* value) {
	return value->countdown_s <= CONSOLE_COUNTDOWN_MAX_S &&
		   memchr(value->speed, '\0', sizeof(value->speed)) != NULL &&
		   (strcmp(value->speed, "default") == 0 ||
			strcmp(value->speed, "16mhz") == 0 ||
			strcmp(value->speed, "33mhz") == 0 ||
			strcmp(value->speed, "40mhz") == 0);
}

static void save(ConsoleSettings value, const char* when) {
	const esp_err_t result =
		console_settings_save(configuration.settings_path, &value);
	if (result != ESP_OK) {
		service_console_printf("Settings were not saved: %s.",
							   esp_err_to_name(result));
		return;
	}
	settings = value;
	service_console_printf("Settings saved. They apply %s.", when);
}

static void show_settings(void) {
	service_console_printf("Settings:");
	service_console_printf("  Speed: %s", settings.speed);
	service_console_printf("  387: %s", settings.fpu ? "on" : "off");
	service_console_printf("  Safe mode: %s", settings.safe ? "on" : "off");
	service_console_printf("  Pre-boot screen: %s",
						   settings.skip_preboot ? "off" : "on");
	service_console_printf("  Countdown: %u s", settings.countdown_s);
}

static void status(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: status");
		return;
	}
	service_console_printf("Version %s.", configuration.version != NULL
											  ? configuration.version
											  : "unknown");
	if (configuration.status != NULL) {
		configuration.status(configuration.context);
	}
	if (guest != NULL && guest->describe != NULL) {
		guest->describe(guest->context);
	} else {
		service_console_printf("Guest unavailable.");
	}
	show_settings();
}

static void radio(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: radio");
		return;
	}
	service_radio_describe();
}

static void display(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: display");
	} else if (configuration.display != NULL) {
		configuration.display(configuration.context);
	} else {
		service_console_printf("Display unavailable.");
	}
}

static void uptime(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: uptime");
		return;
	}
	service_console_printf(
		"Up for %llu s.",
		(unsigned long long)((xTaskGetTickCount() - boot_tick) /
							 configTICK_RATE_HZ));
}

static void reboot(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: reboot");
		return;
	}
	service_console_printf("Device rebooting.");
	if (configuration.reboot != NULL) {
		configuration.reboot(configuration.context);
	}
}

static void speed(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
		return;
	}
	const int length =
		snprintf(value.speed, sizeof(value.speed), "%s", argument);
	if (length < 0 || (size_t)length >= sizeof(value.speed) ||
		!console_settings_valid(&value)) {
		service_console_printf("Usage: speed default|16mhz|33mhz|40mhz");
		return;
	}
	save(value, AT_GUEST_RESET);
}

static bool toggle(const char* argument, bool* value) {
	if (strcmp(argument, "on") == 0 || strcmp(argument, "off") == 0) {
		*value = strcmp(argument, "on") == 0;
		return true;
	}
	return false;
}

static void fpu(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &value.fpu)) {
		save(value, AT_GUEST_RESET);
	} else {
		service_console_printf("Usage: 387 on|off");
	}
}

static void safe(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &value.safe)) {
		save(value, "after Device reboot");
	} else {
		service_console_printf("Usage: safe on|off");
	}
}

static void preboot(const char* argument) {
	ConsoleSettings value = settings;
	bool shown = !value.skip_preboot;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &shown)) {
		value.skip_preboot = !shown;
		save(value, AT_GUEST_RESET);
	} else {
		service_console_printf("Usage: preboot on|off");
	}
}

static void countdown(const char* argument) {
	ConsoleSettings value = settings;
	char* end = NULL;
	const unsigned long seconds = strtoul(argument, &end, 10);
	if (*argument == '\0') {
		show_settings();
	} else if (end != argument && *end == '\0' && seconds >= 1 &&
			   seconds <= CONSOLE_COUNTDOWN_MAX_S) {
		value.countdown_s = (unsigned)seconds;
		save(value, AT_GUEST_RESET);
	} else {
		service_console_printf("Usage: countdown 1..%d",
							   CONSOLE_COUNTDOWN_MAX_S);
	}
}

static void forget(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: forget");
		return;
	}
	const esp_err_t result =
		console_settings_forget(configuration.settings_path);
	if (result == ESP_OK) {
		settings = defaults;
		service_console_printf(
			"Settings forgotten. Defaults apply at the next Guest reset.");
	} else {
		service_console_printf("Settings could not be forgotten: %s.",
							   esp_err_to_name(result));
	}
}

static void reset(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: reset");
	} else if (guest != NULL && guest->reset != NULL) {
		guest->reset(guest->context);
	}
}

static void media(ServiceDrive drive, const char* argument) {
	if (*argument == '\0' || strstr(argument, "..") != NULL ||
		strchr(argument, '\\') != NULL || configuration.storage_root == NULL) {
		service_console_printf(
			"Give a path below the storage of the Device, or - for no media.");
		return;
	}
	char path[PATH];
	const int length =
		snprintf(path, sizeof(path), "%s%s%s", configuration.storage_root,
				 argument[0] == '/' ? "" : "/", argument);
	if (length < 0 || (size_t)length >= sizeof(path)) {
		service_console_printf("The media path is too long.");
		return;
	}
	if (guest == NULL || guest->insert == NULL ||
		!guest->insert(guest->context, drive,
					   strcmp(argument, "-") == 0 ? NULL : path, NULL)) {
		service_console_printf("The drive did not take the media.");
	}
}

static void floppy(const char* argument) {
	media(SERVICE_DRIVE_FLOPPY, argument);
}
static void cdrom(const char* argument) {
	media(SERVICE_DRIVE_CDROM, *argument != '\0' ? argument : "-");
}
static void help(const char* argument);

static const struct {
	const char* name;
	const char* usage;
	Command* run;
} commands[] = {{"help", "help", help},
				{"status", "status", status},
				{"radio", "radio", radio},
				{"display", "display", display},
				{"uptime", "uptime", uptime},
				{"reboot", "reboot", reboot},
				{"speed", "speed default|16mhz|33mhz|40mhz", speed},
				{"387", "387 on|off", fpu},
				{"safe", "safe on|off", safe},
				{"preboot", "preboot on|off", preboot},
				{"countdown", "countdown SECONDS", countdown},
				{"forget", "forget", forget},
				{"reset", "reset", reset},
				{"floppy", "floppy PATH|-", floppy},
				{"cdrom", "cdrom [PATH|-]", cdrom}};

static void help(const char* argument) {
	if (*argument != '\0') {
		service_console_printf("Usage: help");
		return;
	}
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		service_console_printf("%s", commands[i].usage);
	}
}

void console_execute(const char* line) {
	if (lock == NULL) {
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	service_console_printf("> %s", line);
	char input[LINE];
	const int length = snprintf(input, sizeof(input), "%s", line);
	if (length < 0 || (size_t)length >= sizeof(input)) {
		service_console_printf("Command is too long.");
		xSemaphoreGive(lock);
		return;
	}
	char* name = input + strspn(input, " \t");
	char* argument = name + strcspn(name, " \t");
	if (*argument != '\0') {
		*argument++ = '\0';
		argument += strspn(argument, " \t");
	}
	argument[strcspn(argument, "\r\n")] = '\0';
	bool found = *name == '\0';
	for (size_t i = 0; !found && i < sizeof(commands) / sizeof(commands[0]);
		 i++) {
		if (strcmp(name, commands[i].name) == 0) {
			commands[i].run(argument);
			found = true;
		}
	}
	if (!found) {
		service_console_printf("Unknown command: %s. Type help.", name);
	}
	xSemaphoreGive(lock);
}

static void console_line(void* context, const char* line) {
	(void)context;
	console_execute(line);
}

esp_err_t console_init(const ConsoleConfig* config) {
	configuration = *config;
	settings = defaults;
	boot_tick = xTaskGetTickCount();
	service_console_write("", 0);
	lock = xSemaphoreCreateMutex();
	if (lock == NULL) {
		return ESP_ERR_NO_MEM;
	}
	const esp_err_t result =
		console_settings_load(configuration.settings_path, &settings);
	if (result != ESP_OK) {
		settings = defaults;
		service_console_printf("Settings unavailable: %s. Using defaults.",
							   esp_err_to_name(result));
	}
	return result;
}

esp_err_t console_settings_put(const ConsoleSettings* value) {
	if (lock == NULL || !console_settings_valid(value)) {
		return ESP_ERR_INVALID_ARG;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const esp_err_t result =
		console_settings_save(configuration.settings_path, value);
	if (result == ESP_OK) {
		settings = *value;
	}
	xSemaphoreGive(lock);
	return result;
}

ConsoleSettings console_settings(void) {
	if (lock != NULL) {
		xSemaphoreTake(lock, portMAX_DELAY);
	}
	const ConsoleSettings value = settings;
	if (lock != NULL) {
		xSemaphoreGive(lock);
	}
	return value;
}

const ServiceSystem* console_bind(const ServiceSystem* system) {
	if (lock != NULL) {
		xSemaphoreTake(lock, portMAX_DELAY);
	}
	guest = system;
	wrapped = system != NULL ? *system : (ServiceSystem){0};
	wrapped.console_line = console_line;
	if (lock != NULL) {
		xSemaphoreGive(lock);
	}
	return &wrapped;
}
