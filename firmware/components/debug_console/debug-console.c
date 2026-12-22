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

typedef struct {
	const char* name;
	const char* arguments;
	void (*run)(void);
	bool (*apply)(const char* argument);
} Command;

static const ConsoleSettings defaults = {.speed = "default",
										 .countdown_s = CONSOLE_COUNTDOWN_S};
static ConsoleSettings settings;
static ConsoleConfig configuration;
static const ServiceSystem* guest;
static ServiceSystem wrapped;
static SemaphoreHandle_t lock;
static TickType_t boot_tick;

const char* console_speed_label(const char* speed) {
	static const struct {
		const char* name;
		const char* label;
	} speeds[] = {{"default", "Full"},
				  {"16mhz", "16 MHz"},
				  {"33mhz", "33 MHz"},
				  {"40mhz", "40 MHz"}};
	for (size_t i = 0; i < sizeof(speeds) / sizeof(speeds[0]); i++) {
		if (strcmp(speed, speeds[i].name) == 0) {
			return speeds[i].label;
		}
	}
	return NULL;
}

bool console_settings_valid(const ConsoleSettings* value) {
	return value->countdown_s <= CONSOLE_COUNTDOWN_MAX_S &&
		   memchr(value->speed, '\0', sizeof(value->speed)) != NULL &&
		   console_speed_label(value->speed) != NULL;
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
	service_console_printf("  Speed: %s", console_speed_label(settings.speed));
	service_console_printf("  387: %s", settings.fpu ? "on" : "off");
	service_console_printf("  Safe mode: %s", settings.safe ? "on" : "off");
	service_console_printf("  Pre-boot screen: %s",
						   settings.skip_preboot ? "off" : "on");
	service_console_printf("  Countdown: %u s", settings.countdown_s);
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

static bool speed(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
		return true;
	}
	const int length =
		snprintf(value.speed, sizeof(value.speed), "%s", argument);
	if (length < 0 || (size_t)length >= sizeof(value.speed) ||
		!console_settings_valid(&value)) {
		return false;
	}
	save(value, AT_GUEST_RESET);
	return true;
}

static bool toggle(const char* argument, bool* value) {
	if (strcmp(argument, "on") == 0 || strcmp(argument, "off") == 0) {
		*value = strcmp(argument, "on") == 0;
		return true;
	}
	return false;
}

static bool fpu(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &value.fpu)) {
		save(value, AT_GUEST_RESET);
	} else {
		return false;
	}
	return true;
}

static bool safe(const char* argument) {
	ConsoleSettings value = settings;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &value.safe)) {
		save(value, "after Device reboot");
	} else {
		return false;
	}
	return true;
}

static bool preboot(const char* argument) {
	ConsoleSettings value = settings;
	bool shown = !value.skip_preboot;
	if (*argument == '\0') {
		show_settings();
	} else if (toggle(argument, &shown)) {
		value.skip_preboot = !shown;
		save(value, AT_GUEST_RESET);
	} else {
		return false;
	}
	return true;
}

static bool countdown(const char* argument) {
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
	{"speed", "default|16mhz|33mhz|40mhz", .apply = speed},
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
