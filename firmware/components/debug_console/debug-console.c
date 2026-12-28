#include "debug-console.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "settings.h"

enum { LINE = 256, PATH = 768 };

static const char* const AT_GUEST_RESET = "at the next Guest reset";

typedef struct {
	const char* name;
	const char* arguments;
	void (*run)(void);
	bool (*apply)(const char* argument);
} Command;

static const ConsoleSettings defaults = {
	.countdown_s = CONSOLE_COUNTDOWN_S,
	.levels = {.brightness = START_BRIGHTNESS, .volume = START_VOLUME}};
static ConsoleSettings settings;
static portMUX_TYPE settings_lock = portMUX_INITIALIZER_UNLOCKED;
static StaticSemaphore_t saving_memory;
static SemaphoreHandle_t saving;
static ConsoleConfig configuration;
static const ServiceSystem* guest;
static ServiceSystem wrapped;
static SemaphoreHandle_t lock;
static TickType_t boot_tick;

bool console_settings_valid(const ConsoleSettings* value) {
	return value->countdown_s <= CONSOLE_COUNTDOWN_MAX_S;
}

static void replace_except_levels(const ConsoleSettings* value) {
	taskENTER_CRITICAL(&settings_lock);
	const Levels levels = settings.levels;
	settings = *value;
	settings.levels = levels;
	taskEXIT_CRITICAL(&settings_lock);
}

static void show_settings(void) {
	const ConsoleSettings value = console_settings();
	service_console_printf("Settings:");
	service_console_printf("  387: %s", value.fpu ? "on" : "off");
	service_console_printf("  Safe mode: %s", value.safe ? "on" : "off");
	service_console_printf("  Pre-boot screen: %s",
						   value.skip_preboot ? "off" : "on");
	service_console_printf("  Countdown: %u s", value.countdown_s);
}

static void status(void) {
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

static void faults(void) {
	if (guest != NULL && guest->faults != NULL) {
		guest->faults(guest->context);
	} else {
		service_console_printf("Guest unavailable.");
	}
}

static void display(void) {
	if (configuration.display != NULL) {
		configuration.display(configuration.context);
	} else {
		service_console_printf("Display unavailable.");
	}
}

static void usb(void) {
	if (configuration.usb != NULL) {
		configuration.usb(configuration.context);
	} else {
		service_console_printf("USB is not available.");
	}
}

static void uptime(void) {
	service_console_printf(
		"Up for %llu s.",
		(unsigned long long)((xTaskGetTickCount() - boot_tick) /
							 configTICK_RATE_HZ));
}

static void restart(bool force) {
	if (configuration.reboot != NULL) {
		xSemaphoreGive(lock);
		configuration.reboot(configuration.context, force);
		xSemaphoreTake(lock, portMAX_DELAY);
	}
}

static void reboot(void) { restart(false); }

static bool reboot_now(const char* argument) {
	if (strcmp(argument, "force") != 0) {
		return false;
	}
	restart(true);
	return true;
}

static void eject(void) {
	if (configuration.eject == NULL || !configuration.eject()) {
		service_console_printf("USB optical drive unavailable or locked.");
	}
}

static bool toggle(const char* argument, bool* value) {
	if (strcmp(argument, "on") == 0 || strcmp(argument, "off") == 0) {
		*value = strcmp(argument, "on") == 0;
		return true;
	}
	return false;
}

static esp_err_t put_locked(const ConsoleSettings* value) {
	ConsoleSettings next = *value;
	next.levels = console_settings().levels;
	const esp_err_t result =
		console_settings_save(configuration.settings_path, &next);
	if (result == ESP_OK) {
		replace_except_levels(&next);
	}
	return result;
}

static bool change(const char* argument,
				   bool (*parse)(const char* argument, ConsoleSettings* value),
				   const char* when) {
	if (*argument == '\0') {
		show_settings();
		return true;
	}
	xSemaphoreTake(saving, portMAX_DELAY);
	ConsoleSettings value = console_settings();
	const bool parsed = parse(argument, &value);
	const esp_err_t result = parsed ? put_locked(&value) : ESP_OK;
	xSemaphoreGive(saving);
	if (result != ESP_OK) {
		service_console_printf("Settings were not saved: %s.",
							   esp_err_to_name(result));
	} else if (parsed) {
		service_console_printf("Settings saved. They apply %s.", when);
	}
	return parsed;
}

static bool parse_fpu(const char* argument, ConsoleSettings* value) {
	return toggle(argument, &value->fpu);
}

static bool fpu(const char* argument) {
	return change(argument, parse_fpu, AT_GUEST_RESET);
}

static bool parse_safe(const char* argument, ConsoleSettings* value) {
	return toggle(argument, &value->safe);
}

static bool safe(const char* argument) {
	return change(argument, parse_safe, "after Device reboot");
}

static bool parse_preboot(const char* argument, ConsoleSettings* value) {
	bool shown = false;
	const bool parsed = toggle(argument, &shown);
	value->skip_preboot = !shown;
	return parsed;
}

static bool preboot(const char* argument) {
	return change(argument, parse_preboot, AT_GUEST_RESET);
}

static bool parse_countdown(const char* argument, ConsoleSettings* value) {
	char* end = NULL;
	const unsigned long seconds = strtoul(argument, &end, 10);
	value->countdown_s = (unsigned)seconds;
	return end != argument && *end == '\0' && seconds >= 1 &&
		   seconds <= CONSOLE_COUNTDOWN_MAX_S;
}

static bool countdown(const char* argument) {
	if (!change(argument, parse_countdown, AT_GUEST_RESET)) {
		service_console_printf("Usage: countdown 1..%d",
							   CONSOLE_COUNTDOWN_MAX_S);
	}
	return true;
}

#if CONFIG_ESP386_AUDIO_RECORDING
static bool record(const char* argument) {
	bool on = false;
	if (configuration.record == NULL || !toggle(argument, &on)) {
		return false;
	}
	configuration.record(configuration.storage_root, on);
	return true;
}
#endif

static void forget(void) {
	xSemaphoreTake(saving, portMAX_DELAY);
	const esp_err_t result =
		console_settings_forget(configuration.settings_path);
	if (result == ESP_OK) {
		taskENTER_CRITICAL(&settings_lock);
		settings = defaults;
		taskEXIT_CRITICAL(&settings_lock);
	}
	xSemaphoreGive(saving);
	if (result == ESP_OK) {
		service_console_printf(
			"Settings forgotten. Volume resets now, brightness by the next "
			"Device reboot, the rest at the next Guest reset.");
	} else {
		service_console_printf("Settings could not be forgotten: %s.",
							   esp_err_to_name(result));
	}
}

static void reset(void) {
	if (guest != NULL && guest->reset != NULL) {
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

static bool floppy(const char* argument) {
	media(SERVICE_DRIVE_FLOPPY, argument);
	return true;
}

static bool cdrom(const char* argument) {
	media(SERVICE_DRIVE_CDROM, *argument != '\0' ? argument : "-");
	return true;
}

static void help(void);

static const Command commands[] = {
	{"help", .run = help},
	{"status", .run = status},
	{"faults", .run = faults},
	{"radio", .run = service_radio_describe},
	{"display", .run = display},
	{"usb", .run = usb},
	{"uptime", .run = uptime},
	{"reboot", "[force]", .run = reboot, .apply = reboot_now},
	{"eject", .run = eject},
	{"387", "on|off", .apply = fpu},
	{"safe", "on|off", .apply = safe},
	{"preboot", "on|off", .apply = preboot},
	{"countdown", "SECONDS", .apply = countdown},
#if CONFIG_ESP386_AUDIO_RECORDING
	{"record", "on|off", .apply = record},
#endif
	{"forget", .run = forget},
	{"reset", .run = reset},
	{"floppy", "PATH|-", .apply = floppy},
	{"cdrom", "[PATH|-]", .apply = cdrom},
};

static void usage(const Command* command, const char* prefix) {
	service_console_printf("%s%s%s%s", prefix, command->name,
						   command->arguments ? " " : "",
						   command->arguments ? command->arguments : "");
}

static void help(void) {
	for (size_t i = 0; i < sizeof(commands) / sizeof(commands[0]); i++) {
		usage(&commands[i], "");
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
		const Command* command = &commands[i];
		if (strcmp(name, command->name) != 0) {
			continue;
		}
		found = true;
		if (command->run != NULL && *argument == '\0') {
			command->run();
		} else if (command->apply == NULL || !command->apply(argument)) {
			usage(command, "Usage: ");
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
	saving = xSemaphoreCreateMutexStatic(&saving_memory);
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
	if (saving == NULL || !console_settings_valid(value)) {
		return ESP_ERR_INVALID_ARG;
	}
	xSemaphoreTake(saving, portMAX_DELAY);
	const esp_err_t result = put_locked(value);
	xSemaphoreGive(saving);
	return result;
}

void console_levels_press(InputMediaKey key) {
	taskENTER_CRITICAL(&settings_lock);
	levels_press(&settings.levels, key);
	taskEXIT_CRITICAL(&settings_lock);
}

esp_err_t console_levels_save(void) {
	xSemaphoreTake(saving, portMAX_DELAY);
	const ConsoleSettings value = console_settings();
	const esp_err_t result =
		console_settings_save(configuration.settings_path, &value);
	xSemaphoreGive(saving);
	return result;
}

ConsoleSettings console_settings(void) {
	taskENTER_CRITICAL(&settings_lock);
	const ConsoleSettings value = settings;
	taskEXIT_CRITICAL(&settings_lock);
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
