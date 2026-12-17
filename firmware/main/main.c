#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "app-framebuffer.h"
#include "app-splash.h"
#include "capture.h"
#include "debug-console.h"
#include "device-status.h"
#include "driver/gpio.h"
#include "esp_app_desc.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "ethernet.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest-service.h"
#include "input_usb.h"
#include "levels.h"
#include "machine.h"
#include "memory-budget.h"
#include "openrazer.h"
#include "port-display.h"
#include "port-sound.h"
#include "recovery.h"
#include "sdkconfig.h"
#include "storage.h"
#include "trace.h"

#if CONFIG_ESP_HOSTED
#include "bluetooth.h"
#endif

enum { PORT = 80, USER_LED_PIN = GPIO_NUM_2, USER_LED_LIT_LEVEL = 0 };

extern const uint8_t _binary_bios_bin_start[];
extern const uint8_t _binary_bios_bin_end[];
extern const uint8_t _binary_vgabios_bin_start[];
extern const uint8_t _binary_vgabios_bin_end[];

static _Atomic(const ServiceSystem*) running;
static portMUX_TYPE levels_lock = portMUX_INITIALIZER_UNLOCKED;
static Levels levels;

static void report(const char* part, esp_err_t result) {
	service_console_printf(
		"%s %s.", part, result == ESP_OK ? "ready" : esp_err_to_name(result));
}

static void service_url(char* url, size_t capacity) {
#if CONFIG_ESP_HOSTED
	char address[32];
	const bool known = service_wifi_address(address, sizeof(address));
#else
	const EthernetStatus ethernet = ethernet_device_address();
	const char* address = ethernet.address;
	const bool known = ethernet.has_address;
#endif
	if (!known) {
		(void)snprintf(url, capacity, "No network address");
	} else {
		(void)snprintf(url, capacity, "http://%s/", address);
	}
}

static bool keyboard_connected(void) {
#if CONFIG_ESP_HOSTED
	if (bluetooth_keyboard_connected()) {
		return true;
	}
#endif
	return input_usb_keyboard();
}

static void keyboard_leds(unsigned ps2_leds) {
	input_usb_leds(ps2_leds);
#if CONFIG_ESP_HOSTED
	bluetooth_leds(ps2_leds);
#endif
}

static void user_led(bool lit) {
	(void)gpio_set_level(USER_LED_PIN,
						 lit ? USER_LED_LIT_LEVEL : !USER_LED_LIT_LEVEL);
}

static void reboot(void* context) {
	(void)context;
	esp_restart();
}

static void key(void* context, int code, bool down) {
	(void)context;
	const ServiceSystem* system = atomic_load(&running);
	if (system != NULL) {
		system->key(system->context, code, down);
	}
}

static void mouse(void* context, int dx, int dy, int wheel, unsigned buttons) {
	(void)context;
	const ServiceSystem* system = atomic_load(&running);
	if (system != NULL) {
		system->mouse(system->context, dx, dy, wheel, buttons);
	}
}

static void media(InputMediaKey pressed) {
	taskENTER_CRITICAL(&levels_lock);
	levels_press(&levels, pressed);
	const Levels now = levels;
	taskEXIT_CRITICAL(&levels_lock);
	if (pressed == INPUT_BRIGHTNESS_UP || pressed == INPUT_BRIGHTNESS_DOWN) {
		display_port_brightness(now.brightness);
		sound_port_feedback(SOUND_FEEDBACK_BRIGHTNESS);
	} else {
		display_port_volume(now.volume, now.muted, sound_port_volume);
		sound_port_feedback(SOUND_FEEDBACK_VOLUME);
	}
}

static void usb_started(esp_err_t result) { report("USB input", result); }

void app_main(void) {
	trace_start();
	memory_budget_apply();
	const ConsoleConfig console = {
		.version = esp_app_get_description()->version,
		.storage_root = "/sdcard",
		.status = device_console_status,
		.display = device_display_status,
		.reboot = reboot,
#if CONFIG_ESP386_AUDIO_RECORDING
		.record = sound_capture,
#endif
	};
	report("Settings", console_init(&console));
	(void)console_bind(NULL);
	const esp_err_t console_result = console_usb_start();
	report("Debug console", console_result);
	service_console_printf("ESP386DX %s (%s).",
						   esp_app_get_description()->version, ESP386_VARIANT);
	const esp_err_t sound_result = sound_port_start();
	report("Sound", sound_result);
	const ConsoleSettings settings = console_settings();
	const bool start_guest =
		!settings.safe &&
		machine_reserve_ram((size_t)BUDGET_GUEST_MEMORY_MB * 1024 * 1024);
	if (!settings.safe && !start_guest) {
		service_console_printf(
			"Guest RAM allocation failed. Starting recovery.");
	}
	input_key_state_init();
	Framebuffer* framebuffer = app_framebuffer_create();
	openrazer_start(framebuffer, app_splash_years);
	levels = levels_start;
	const InputSink sink = {.key = key, .mouse = mouse, .media = media};
	input_usb_start(sink, usb_started);
	const bool display_on = display_port_start(framebuffer);
	device_display_status(NULL);
	if (display_on && start_guest) {
		app_splash_start();
	}
	const esp_err_t storage = storage_device_start();
	report("Storage", storage);
	service_console_printf("%s", storage_status());
	Bridge* network = NULL;
	report("Ethernet", ethernet_device_start(&network));
#if CONFIG_ESP_HOSTED
	report("Bluetooth input", bluetooth_start(sink));
#endif
	machine_roms(_binary_bios_bin_start,
				 (size_t)((uintptr_t)_binary_bios_bin_end -
						  (uintptr_t)_binary_bios_bin_start),
				 _binary_vgabios_bin_start,
				 (size_t)((uintptr_t)_binary_vgabios_bin_end -
						  (uintptr_t)_binary_vgabios_bin_start));
	service_console_printf("BIOS: SeaBIOS 1.17.0");
	uint8_t base_mac[6] = {0};
	if (network != NULL) {
		memcpy(base_mac, network->device_mac, sizeof(base_mac));
	} else {
		report("Device MAC", esp_read_mac(base_mac, ESP_MAC_ETH));
	}
	const ServiceSystem* system = NULL;
	if (start_guest) {
		const GuestConfig guest = {
			.framebuffer = framebuffer,
			.before_boot = app_splash_finish,
			.storage_root = storage_root(),
			.bios = ":bios",
			.vga_bios = ":vgabios",
			.version = esp_app_get_description()->version,
			.address = service_url,
			.keyboard = keyboard_connected,
			.base_mac = base_mac,
			.bridge = network,
			.sound = sound_result == ESP_OK ? sound_port_submit : NULL,
			.leds = keyboard_leds,
			.user_led = user_led};
		user_led(false);
		(void)gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << USER_LED_PIN,
										   .mode = GPIO_MODE_OUTPUT});
		system = guest_service_start(&guest);
	}
	if (system != NULL) {
		service_console_printf("Guest started with %u MB RAM.",
							   (unsigned)BUDGET_GUEST_MEMORY_MB);
	} else {
		machine_release_unused_ram();
		app_splash_cancel();
		system = recovery_system(framebuffer, settings.safe);
	}
	system = console_bind(system);
	atomic_store(&running, system);
	static ServiceConfig service = {.port = PORT,
									.device_status = device_status};
	service.storage_root = storage_root();
	report("Service interface", service_start(&service, system));
	console_execute("status");
	if (console_result != ESP_OK) {
		for (;;) {
			service_poll();
			vTaskDelay(pdMS_TO_TICKS(10));
		}
	}
}
