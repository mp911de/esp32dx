#include "device-status.h"

#include <stdio.h>
#include <sys/time.h>

#include "esp_heap_caps.h"
#include "ethernet.h"
#include "input_usb.h"
#include "network-time.h"
#include "port-display.h"
#include "psram.h"
#include "service.h"
#include "storage.h"

void device_display_status(void* context) {
	(void)context;
	service_console_printf("%s", display_port_status()->message);
}

void device_console_status(void* context) {
	(void)context;
	const EthernetStatus ethernet = ethernet_device_address();
	service_console_printf("%s", storage_status());
	service_console_printf("Ethernet %s. Link %s. Address %s.",
						   ethernet.ready ? "ready" : "unavailable",
						   ethernet.link ? "up" : "down",
						   ethernet.has_address ? ethernet.address : "none");
	service_console_printf("%s", display_port_status()->message);
	const size_t desktop = service_screen_bytes();
	if (desktop != 0) {
		service_console_printf("Remote desktop on, %zu bytes of PSRAM.",
							   desktop);
	} else {
		service_console_printf("Remote desktop off.");
	}

	char devices[96];
	(void)input_usb_status(devices, sizeof(devices));
	service_console_printf("%s", devices);

	service_console_printf(
		"Free memory: internal %u bytes, PSRAM %u bytes. Largest PSRAM block "
		"%u bytes.",
		(unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL |
										  MALLOC_CAP_8BIT),
		(unsigned)psram_free(), (unsigned)psram_largest());
}

size_t device_status(char* json, size_t capacity) {
	const DisplayStatus* display = display_port_status();
	struct timeval now;
	gettimeofday(&now, NULL);
	const int length = snprintf(
		json, capacity,
		"{\"psram_free\":%zu,\"psram_largest\":%zu,\"internal_free\":%zu,"
		"\"utc_ms\":%lld,\"sntp_sync_s\":%lu,"
		"\"display\":{\"on\":%s,\"message\":\"%s\"}}",
		psram_free(), psram_largest(),
		heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT),
		(long long)now.tv_sec * 1000 + now.tv_usec / 1000,
		(unsigned long)network_time_last_sync(), display->on ? "true" : "false",
		display->message);
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}
