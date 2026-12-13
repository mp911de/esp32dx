#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "budget.h"
#include "debug-console.h"
#include "driver/gpio.h"
#include "dummy.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "ethernet-idf.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest.h"
#include "input_usb.h"
#include "lights.h"
#include "machine.h"
#include "port-display.h"
#include "port-sound.h"
#include "sdkconfig.h"
#include "storage.h"

#if CONFIG_ESP_HOSTED
#include "radio.h"
#endif

enum {
	USB_START_STACK = 4096,
	PORT = 80,
	USER_LED_PIN = GPIO_NUM_2,
	USER_LED_LIT_LEVEL = 0
};

extern const uint8_t _binary_bios_bin_start[];
extern const uint8_t _binary_bios_bin_end[];
extern const uint8_t _binary_vgabios_bin_start[];
extern const uint8_t _binary_vgabios_bin_end[];

static _Atomic(const ServiceSystem*) running;
static atomic_bool guest_ready;
static bool display_on;
static char display_state[160] = "Display off: the Guest has not started.";
static _Atomic(esp_err_t) sound_result = ESP_ERR_INVALID_STATE;
static _Atomic(esp_err_t) input_result = ESP_ERR_INVALID_STATE;
static _Atomic(esp_err_t) ethernet_result = ESP_ERR_INVALID_STATE;
static _Atomic(const char*) guest_status = "Guest has not started.";

static void report(const char* part, esp_err_t result) {
	service_console_printf(
		"%s %s.", part, result == ESP_OK ? "ready" : esp_err_to_name(result));
}

static bool network_address(char* address, size_t capacity, bool* link) {
	const bool network_ready = atomic_load(&ethernet_result) == ESP_OK;
	char network[384] = "";
	if (network_ready) {
		(void)ethernet_device_status(network, sizeof(network));
	}
	*link = strstr(network, "\"link\":true") != NULL;
	(void)snprintf(address, capacity, "none");
	const char* start = strstr(network, "\"address\":\"");
	if (start != NULL) {
		start += strlen("\"address\":\"");
		const size_t length = strcspn(start, "\"");
		if (length < capacity && strncmp(start, "0.0.0.0\"", 8) != 0) {
			memcpy(address, start, length);
			address[length] = '\0';
		}
	}
	return network_ready;
}

static void service_url(char* url, size_t capacity) {
	char address[32];
#if CONFIG_ESP_HOSTED
	const bool known = service_wifi_address(address, sizeof(address));
#else
	bool link = false;
	(void)network_address(address, sizeof(address), &link);
	const bool known = strcmp(address, "none") != 0;
#endif
	if (!known) {
		(void)snprintf(url, capacity, "No network address");
	} else {
		(void)snprintf(url, capacity, "http://%s/", address);
	}
}

static bool keyboard_connected(void) {
#if CONFIG_ESP_HOSTED
	if (radio_bluetooth_keyboard()) {
		return true;
	}
#endif
	return atomic_load(&input_result) == ESP_OK && input_usb_keyboard();
}

static void keyboard_leds(unsigned ps2_leds) {
	if (atomic_load(&input_result) == ESP_OK) {
		input_usb_leds(ps2_leds);
	}
#if CONFIG_ESP_HOSTED
	radio_bluetooth_leds(ps2_leds);
#endif
}

static void display(void* context) {
	(void)context;
	service_console_printf("%s", display_state);
	char line[192];
	if (display_on && display_port_health(line, sizeof(line)) != 0) {
		service_console_printf("%s", line);
	}
	for (unsigned int i = 0;
		 display_on && display_port_registers(line, sizeof(line), i) != 0;
		 i++) {
		service_console_printf("%s", line);
	}
}

static void status(void* context) {
	(void)context;
	char address[32];
	bool link = false;
	const bool network_ready = network_address(address, sizeof(address), &link);
	service_console_printf("%s", storage_status());
	service_console_printf("Ethernet %s. Link %s. Address %s.",
						   network_ready ? "ready" : "unavailable",
						   link ? "up" : "down", address);
	service_console_printf("%s", display_state);
	const size_t desktop = service_screen_bytes();
	if (desktop != 0) {
		service_console_printf("Remote desktop on, %zu bytes of PSRAM.",
							   desktop);
	} else {
		service_console_printf("Remote desktop off.");
	}
	if (input_result == ESP_OK) {
		char devices[96];
		(void)input_usb_status(devices, sizeof(devices));
		service_console_printf("%s", devices);
	} else {
		service_console_printf("USB input unavailable.");
	}
	if (!guest_ready) {
		service_console_printf("%s", guest_status);
	}
	service_console_printf(
		"Free memory: internal %u bytes, PSRAM %u bytes. Largest PSRAM block "
		"%u bytes.",
		(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
										  MALLOC_CAP_8BIT),
		(unsigned)psram_free(), (unsigned)psram_largest());
}

static void user_led(bool lit) {
	(void)gpio_set_level(USER_LED_PIN,
						 lit ? USER_LED_LIT_LEVEL : !USER_LED_LIT_LEVEL);
}

static void reboot(void* context) {
	(void)context;
	esp_restart();
}

static const ServiceSystem* served;

static void service_key(void* context, int code, bool down) {
	input_held_key(INPUT_SOURCE_SERVICE, served->key, context, code, down);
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

static void start_usb(void* unused) {
	(void)unused;
	const esp_err_t result = input_usb_start(key, mouse, NULL);
	atomic_store(&input_result, result);
	report("USB input", result);
	vTaskDelete(NULL);
}

static size_t device_status(char* json, size_t capacity) {
	const int length = snprintf(
		json, capacity,
		"{\"psram_free\":%zu,\"psram_largest\":%zu,\"internal_free\":%zu,"
		"\"display\":{\"on\":%s,\"message\":\"%s\"}}",
		psram_free(), psram_largest(),
		heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
		display_on ? "true" : "false", display_state);
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

static void start_display(Picture* picture) {
	if (picture == NULL) {
		(void)snprintf(display_state, sizeof(display_state),
					   "Display off: there is no memory for the picture.");
		return;
	}
	const size_t largest = psram_largest();
	const esp_err_t result = display_port_start(picture);
	display_on = result == ESP_OK;
	if (display_on) {
		guest_picture_shown();
		(void)snprintf(display_state, sizeof(display_state),
					   "Display on: %s %ux%u, %zu bytes of PSRAM.",
					   display_port_name(), display_port_size().width,
					   display_port_size().height,
					   (size_t)DISPLAY_PORT_PSRAM_BYTES);
	} else if (result == ESP_ERR_NOT_FOUND) {
		(void)snprintf(display_state, sizeof(display_state),
					   "Display off: no monitor was connected at start.");
	} else if (result == ESP_ERR_NO_MEM) {
		(void)snprintf(display_state, sizeof(display_state),
					   "Display off: the HDMI frames need %zu bytes of PSRAM "
					   "and the largest free block had %zu.",
					   (size_t)DISPLAY_PORT_PSRAM_BYTES, largest);
	} else {
		(void)snprintf(display_state, sizeof(display_state), "Display off: %s.",
					   esp_err_to_name(result));
	}
}

void app_main(void) {
	budget_apply();
	const ConsoleConfig console = {
		.version = esp_app_get_description()->version,
		.storage_root = "/sdcard",
		.status = status,
		.display = display,
		.reboot = reboot};
	report("Settings", console_init(&console));
	(void)console_bind(NULL);
	report("Debug console", console_usb_start());
	service_console_printf("esp386dx %s (%s).",
						   esp_app_get_description()->version, ESP386_VARIANT);
	const ConsoleSettings settings = console_settings();
	input_held_start();
	lights_start();
	if (xTaskCreate(start_usb, "usb start", USB_START_STACK, NULL,
					uxTaskPriorityGet(NULL), NULL) != pdPASS) {
		report("USB input", ESP_ERR_NO_MEM);
	}
	start_display(guest_picture());
	service_console_printf("%s", display_state);
	if (display_on && !settings.safe) {
		guest_splash_start();
	}
	const esp_err_t storage = storage_device_start();
	report("Storage", storage);
	service_console_printf("%s", storage_status());
	Ethernet* network = NULL;
	ethernet_result = ethernet_device_start(&network);
	report("Ethernet", ethernet_result);
	sound_result = sound_port_start();
	report("Sound", sound_result);
#if CONFIG_ESP_HOSTED
	report("Bluetooth input", radio_bluetooth_start(key, mouse, NULL));
#endif
	machine_roms(_binary_bios_bin_start,
				 (size_t)((uintptr_t)_binary_bios_bin_end -
						  (uintptr_t)_binary_bios_bin_start),
				 _binary_vgabios_bin_start,
				 (size_t)((uintptr_t)_binary_vgabios_bin_end -
						  (uintptr_t)_binary_vgabios_bin_start));
	service_console_printf(
		"BIOS: SeaBIOS 1.17.0, LGPL-3.0, firmware/cmake/seabios.cmake source "
		"recipe.");
	uint8_t base_mac[6] = {0};
	if (network != NULL) {
		memcpy(base_mac, network->device_mac, sizeof(base_mac));
	} else {
		report("Device MAC", esp_read_mac(base_mac, ESP_MAC_ETH));
	}
	if (settings.safe) {
		guest_status =
			"Guest disabled by recovery setting. Use safe off, then reboot.";
	} else {
		const GuestConfig guest = {
			.storage_root = storage_root(),
			.bios = ":bios",
			.vga_bios = ":vgabios",
			.version = esp_app_get_description()->version,
			.address = service_url,
			.keyboard = keyboard_connected,
			.memory_mb = BUDGET_GUEST_MEMORY_MB,
			.base_mac = base_mac,
			.ethernet = network,
			.sound = sound_result == ESP_OK ? sound_port_submit : NULL,
			.leds = keyboard_leds,
			.user_led = user_led};
		user_led(false);
		(void)gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << USER_LED_PIN,
										   .mode = GPIO_MODE_OUTPUT});
		running = guest_start(&guest);
		guest_ready = running != NULL;
		static char started[48];
		(void)snprintf(started, sizeof(started),
					   "Guest started with %u MiB RAM.",
					   (unsigned)BUDGET_GUEST_MEMORY_MB);
		guest_status =
			running != NULL
				? started
				: "Guest could not start. Recovery console remains available.";
	}
	service_console_printf("%s", guest_status);
	if (running == NULL) {
		guest_splash_cancel();
		running = dummy_system(settings.safe ? SAFE_NOTICE : NULL);
	}
	running = console_bind(running);
	static ServiceConfig service = {.port = PORT,
									.device_status = device_status};
	service.storage_root = storage_root();
	served = running;
	static ServiceSystem held;
	held = *served;
	held.key = service_key;
	report("Service interface", service_start(&service, &held));
	console_execute("status");
}
