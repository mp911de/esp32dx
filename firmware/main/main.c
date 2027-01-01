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
#include "esp_attr.h"
#include "esp_log.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_vfs_fat.h"
#include "ethernet.h"
#include "failure.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest-service.h"
#include "input_usb.h"
#include "machine.h"
#include "memory-budget.h"
#include "nvs-store.h"
#include "openrazer.h"
#include "optical.h"
#include "port-display.h"
#include "port-sound.h"
#include "port-touch.h"
#include "recovery.h"
#include "roms.h"
#include "sdkconfig.h"
#include "storage.h"
#include "trace.h"
#include "translation.h"

#if CONFIG_ESP_HOSTED
#include "bluetooth.h"
#include "wifi.h"
#endif
#ifdef ESP386_MT32
#include "mt32.h"
#endif

enum { PORT = 80, USER_LED_PIN = GPIO_NUM_2, USER_LED_LIT_LEVEL = 0 };

static _Atomic(const ServiceSystem*) running;

static void report(const char* part, esp_err_t result) {
	service_console_printf(
		"%s: %s", part, result == ESP_OK ? "Ready" : esp_err_to_name(result));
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

static void reboot(void* context, bool force) {
	(void)context;
	const char* error = force ? NULL : guest_save_floppy();
	if (error != NULL) {
		service_console_printf("Drive A is not saved: %s", error);
		service_console_printf(
			"\"reboot force\" restarts and loses its changes.");
		return;
	}
	service_console_printf("Device rebooting.");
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

static void merge_touch_event(void* context, int dx, int dy, int wheel,
							  unsigned buttons) {
	input_merge_mouse_event(INPUT_SOURCE_TOUCH, mouse, context, dx, dy, wheel,
							buttons);
}

static void media(InputMediaKey pressed) {
	if (pressed == INPUT_EJECT) {
		optical_eject();
		return;
	}
	console_levels_press(pressed);
	if (pressed == INPUT_BRIGHTNESS_UP || pressed == INPUT_BRIGHTNESS_DOWN) {
		display_show_brightness();
		sound_request_feedback(SOUND_FEEDBACK_BRIGHTNESS);
	} else {
		display_show_volume();
		sound_request_feedback(SOUND_FEEDBACK_VOLUME);
	}
	const esp_err_t saved = console_levels_save();
	if (saved != ESP_OK) {
		report("Brightness and volume", saved);
	}
}

static void usb_started(esp_err_t result) { report("USB input", result); }

static void ethernet_started(esp_err_t result) { report("Ethernet", result); }

#ifdef ESP386_MT32
static void start_mt32(Problem* problem) {
	RomImage image;
	if (!roms_mt32(&image, problem)) {
		ESP_LOGW("mt32", "%s", problem->reason);
	} else if (!mt32_start(image.data, image.length)) {
		esp_partition_munmap(image.mapping);
		ESP_LOGW("mt32", "MT-32 image rejected");
	} else {
		ESP_LOGI("mt32", "MT-32 ready");
	}
}
#endif

void esp386_app_main(void) {
	device_banner();
	trace_start();
	memory_budget_apply();
	optical_on_eject(display_show_eject);
	const ConsoleConfig console = {
		.storage_root = "/sdcard",
		.status = device_console_status_print,
		.display = device_display_status_print,
		.usb = device_usb_status_print,
		.reboot = reboot,
		.eject = optical_eject,
#if CONFIG_ESP386_AUDIO_RECORDING
		.record = sound_capture,
#endif
	};
	report("NVS", nvs_store_start());
	report("Settings", console_init(&console));
	(void)console_bind(NULL);
	const esp_err_t console_result = console_usb_start();
	report("Debug console", console_result);
	const ConsoleSettings settings = console_settings();
	EXT_RAM_BSS_ATTR static Problem problem;
	const size_t requested = (size_t)BUDGET_GUEST_MEMORY_MB * 1024 * 1024;
	bool start_guest = !settings.safe && !failure_previous_boot(&problem);
	if (start_guest && !machine_reserve_ram(requested)) {
		start_guest = false;
		failure_memory(&problem, requested, psram_largest());
	}
	input_key_state_init();
	Framebuffer* framebuffer = app_framebuffer_create();
	openrazer_start(framebuffer, app_splash_years);
	const InputSink sink = {.key = key, .mouse = mouse, .media = media};
	input_usb_start(sink, usb_started);
	const bool display_on = display_port_start(framebuffer);
	device_display_status_print(NULL);
	if (display_on && start_guest) {
		app_splash_start();
	}
	const esp_vfs_fat_mount_config_t resources = {.max_files = 1};
	report("Resources", esp_vfs_fat_spiflash_mount_ro("/resources", "resources",
													  &resources));
	const esp_err_t sound_result = sound_port_start(guest_finish_audio);
	report("Sound", sound_result);
	const esp_err_t storage = storage_device_start();
	if (storage == ESP_OK) {
		service_console_printf("%s", storage_status());
	} else {
		service_console_printf("Storage: %s (%s)", storage_status(),
							   esp_err_to_name(storage));
	}
#if CONFIG_ESP386_BART
	if (storage == ESP_OK) {
		translation_start();
	}
#endif
	Bridge* network = ethernet_device_start(ethernet_started);
#if CONFIG_ESP_HOSTED
#if CONFIG_BT_ENABLED
	report("Bluetooth input", bluetooth_start(sink));
#endif
	wifi_start();
#endif
	uint8_t base_mac[6] = {0};
	if (network != NULL) {
		memcpy(base_mac, network->device_mac, sizeof(base_mac));
	} else {
		report("Device MAC", esp_read_mac(base_mac, ESP_MAC_ETH));
	}
	const ServiceSystem* system = NULL;
	if (start_guest && roms_start(&problem)) {
#ifdef ESP386_MT32
		start_mt32(&problem);
#endif
		const GuestConfig guest = {
			.framebuffer = framebuffer,
			.before_boot = app_splash_finish,
			.cpu_abort = failure_cpu,
			.storage_lost = failure_storage,
			.disk_failed = failure_disk,
			.storage_root = storage_root(),
			.bios = ":bios",
			.vga_bios = ":vgabios",
			.version = esp_app_get_description()->version,
			.variant = ESP386_VARIANT,
			.address = service_url,
			.keyboard = keyboard_connected,
			.base_mac = base_mac,
			.text_rows = display_port_text_rows(),
			.bridge = network,
			.sound = sound_result == ESP_OK ? sound_queue_audio : NULL,
			.leds = keyboard_leds,
			.user_led = user_led};
		user_led(false);
		(void)gpio_config(&(gpio_config_t){.pin_bit_mask = 1ULL << USER_LED_PIN,
										   .mode = GPIO_MODE_OUTPUT});
		system = guest_service_start(&guest);
		if (!system) {
			failure_startup(&problem, guest_start_error());
		}
	}
	if (system == NULL) {
		machine_release_unused_ram();
		app_splash_cancel();
		if (!settings.safe) {
			failure_show(framebuffer, &problem);
		}
		system = recovery_system(framebuffer, settings.safe,
								 settings.safe ? NULL : problem.reason);
	}
	system = console_bind(system);
	atomic_store(&running, system);
	const DisplayTouch touch = display_port_touch();
	if (touch.address != 0) {
		report("Touch",
			   touch_port_start(touch, (InputSink){.mouse = merge_touch_event,
												   .point = guest_point}));
	}
	static ServiceConfig service = {.port = PORT,
									.variant = ESP386_VARIANT,
									.device_status = device_status_json,
									.usb_table = device_usb_table_json,
									.eject_optical = optical_eject};
#if CONFIG_ESP386_BART
	static const ServiceTranslation translation = {
		translation_pull, translation_json, translation_panel,
		translation_clear};
	service.translation = &translation;
#endif
	service.storage_root = storage_root();
	service.version = esp_app_get_description()->version;
	service.crash_dump = failure_crash_dump(&service.crash_dump_size);
	const esp_err_t service_result = service_start(&service, system);
	report("Service interface", service_result);
	if (service_result == ESP_OK) {
		device_announce(PORT);
	}
	app_splash_init_done();
	if (console_result != ESP_OK) {
		for (;;) {
			service_poll();
			vTaskDelay(pdMS_TO_TICKS(10));
		}
	}
}
