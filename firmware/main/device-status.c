#include "device-status.h"

#include <stdio.h>
#include <sys/time.h>

#include "announce.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_chip_info.h"
#include "esp_clk_tree.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "ethernet.h"
#include "input_usb.h"
#include "network-time.h"
#include "optical.h"
#include "port-display.h"
#include "psram.h"
#include "radio.h"
#include "service.h"
#include "storage.h"

typedef struct {
	const char* model;
	char revision[8];
	char serial[18];
	uint8_t mac[6];
	unsigned cores;
} Identity;

static Identity identify(void) {
	Identity own = {0};
	esp_chip_info_t chip;
	esp_chip_info(&chip);
	(void)esp_efuse_mac_get_default(own.mac);
	own.model = chip.model == CHIP_ESP32P4 ? "ESP32-P4" : CONFIG_IDF_TARGET;
	own.cores = chip.cores;
	(void)snprintf(own.revision, sizeof(own.revision), "v%u.%u",
				   chip.revision / 100U, chip.revision % 100U);
	(void)snprintf(own.serial, sizeof(own.serial),
				   "%02X:%02X:%02X:%02X:%02X:%02X", own.mac[0], own.mac[1],
				   own.mac[2], own.mac[3], own.mac[4], own.mac[5]);
	return own;
}

void device_chip_description(char* text, size_t capacity) {
	const Identity own = identify();
	(void)snprintf(text, capacity, "%s rev %s, %u HP cores @ %d MHz", own.model,
				   own.revision, own.cores, CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ);
}

static void print_identity(const char* label) {
	char chip[64];
	device_chip_description(chip, sizeof(chip));
	service_console_printf("%s %s (%s)", label,
						   esp_app_get_description()->version, ESP386_VARIANT);
	uint32_t hz = 0;
	if (esp_clk_tree_src_get_freq_hz(SOC_MOD_CLK_RTC_FAST,
									 ESP_CLK_TREE_SRC_FREQ_PRECISION_CACHED,
									 &hz) == ESP_OK &&
		hz) {
		const unsigned tenths = (hz + 50000U) / 100000U;
		service_console_printf("%s, 1 LP core @ %u.%u MHz", chip, tenths / 10,
							   tenths % 10);
	} else {
		service_console_printf("%s, 1 LP core", chip);
	}
}

void device_banner(void) {
	print_identity("ESP386DX");
	service_console_printf("%s", "");
}

void device_display_status_print(void* context) {
	(void)context;
	service_console_printf("%s", display_port_status()->message);
}

void device_console_status_print(void* context) {
	(void)context;
	print_identity("Version:");
	const EthernetStatus ethernet = ethernet_device_address();
	service_console_printf("%s", storage_status());
	if (!ethernet.ready) {
		service_console_printf("Ethernet: Unavailable");
	} else if (!ethernet.link) {
		service_console_printf("Ethernet: Ready (Link down)");
	} else {
		service_console_printf("Ethernet: Ready (Link up)%s%s",
							   ethernet.has_address ? ", " : "",
							   ethernet.has_address ? ethernet.address : "");
	}
	service_console_printf("%s", display_port_status()->message);
	const size_t desktop = service_screen_bytes();
	if (desktop != 0) {
		service_console_printf("Snapshot: %zu KB", desktop / 1024);
	}

	char devices[96];
	(void)input_usb_status(devices, sizeof(devices));
	service_console_printf("%s", devices);

	const size_t sram =
		heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	service_console_printf(
		"Free: SRAM %zu KB, PSRAM %zu KB (largest block %zu KB)", sram / 1024,
		psram_free() / 1024, psram_largest() / 1024);
}

static void print_line(const char* line) { service_console_printf("%s", line); }

void device_usb_status_print(void* context) {
	(void)context;
	EXT_RAM_BSS_ATTR static UsbDevice list[USB_DEVICES];
	usb_devices_print(list, input_usb_devices(list), print_line);
}

size_t device_usb_table_json(char* json, size_t capacity) {
	EXT_RAM_BSS_ATTR static UsbDevice list[USB_DEVICES];
	return usb_devices_json(list, input_usb_devices(list), json, capacity);
}

void device_announce(uint16_t port) {
	const Identity own = identify();
	char host[24];
	(void)snprintf(host, sizeof(host), "esp386dx-%02x%02x%02x", own.mac[3],
				   own.mac[4], own.mac[5]);
	const AnnounceText text[] = {
		{"txtvers", "1"},        {"serial", own.serial},
		{"chip", own.model},     {"rev", own.revision},
		{"radio", radio_chip()}, {"display", display_port_status()->message},
	};
	network_announce(host, port, text, sizeof(text) / sizeof(text[0]));
}

size_t device_status_json(char* json, size_t capacity) {
	char optical[32];
	if (!optical_name(optical)) {
		optical[0] = 0;
	}
	const DisplayStatus* display = display_port_status();
	const Identity own = identify();
	struct timeval now;
	gettimeofday(&now, NULL);
	const int length = snprintf(
		json, capacity,
		"{\"psram_free\":%zu,\"psram_largest\":%zu,\"internal_free\":%zu,"
		"\"utc_ms\":%lld,\"sntp_sync_s\":%lu,"
		"\"optical\":\"%s\",\"display\":{\"on\":%s,\"message\":\"%s\"},"
		"\"chip\":{\"model\":\"%s\",\"revision\":\"%s\"},"
		"\"serial\":\"%s\",\"radio\":\"%s\"}",
		psram_free(), psram_largest(),
		heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
		(long long)now.tv_sec * 1000 + now.tv_usec / 1000,
		(unsigned long)network_time_last_sync(), optical,
		display->on ? "true" : "false", display->message, own.model,
		own.revision, own.serial, radio_chip());
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}
