#include <stdio.h>

#include "bluetooth.h"
#include "internal.h"
#include "wifi.h"

static void describe_wifi(void) {
	WifiStatus wifi = {0};
	wifi_status(&wifi);
	switch (wifi.state) {
		case WIFI_ABSENT:
			service_console_printf("Wi-Fi: No radio");
			break;
		case WIFI_SETUP:
			service_console_printf("Wi-Fi: Setup");
			break;
		case WIFI_JOINING:
			service_console_printf("Wi-Fi: Joining %s", wifi.ssid);
			break;
		case WIFI_JOINED:
			service_console_printf("SSID:    %s", wifi.ssid);
			service_console_printf("Address: %s", wifi.address);
			break;
		case WIFI_FAILED:
			if (wifi.disconnect_reason) {
				service_console_printf("Wi-Fi: Disconnect reason %u",
									   (unsigned)wifi.disconnect_reason);
			} else {
				service_console_printf("Wi-Fi: %s",
									   wifi.error ? wifi.error : "Failed");
			}
			break;
	}
	if (wifi.setup_open) {
		service_console_printf("Setup network: %s", wifi.setup_network);
	}
}

static void describe_device(const char* list, const PairingDevice* device,
							bool found) {
	char address[PAIRING_ADDRESS_TEXT];
	pairing_address_text(device->address, address);
	const char* name = device->name[0] != '\0' ? device->name : "unnamed";
	if (found) {
		service_console_printf("%s %s, %s, %s, %d dBm", list, address, name,
							   pairing_kind_name(device->kind), device->signal);
	} else {
		service_console_printf("%s %s, %s, %s, %s%s.", list, address, name,
							   pairing_kind_name(device->kind),
							   device->connected ? "connected" : "disconnected",
							   device->unreadable ? ", keys unreadable" : "");
	}
}

void service_radio_describe(void) {
	describe_wifi();
	Pairing pairing;
	bluetooth_status(&pairing);
	const char* status = NULL;
	char sentence[PAIRING_SENTENCE];
	switch (pairing.state) {
		case PAIRING_IDLE:
			status = "Idle";
			break;
		case PAIRING_ABSENT:
			status = "No radio";
			break;
		case PAIRING_SCANNING:
			status = "Scanning";
			break;
		case PAIRING_STARTING:
			status = "Starting";
			break;
		case PAIRING_LOST:
			status = "Radio offline";
			break;
		case PAIRING_SILENT:
			status = "Radio timeout";
			break;
		default:
			(void)pairing_format_status(&pairing, sentence, sizeof(sentence));
			status = sentence;
			break;
	}
	service_console_printf("Bluetooth: %s", status);
	for (size_t index = 0; index < pairing.paired_count; index++) {
		describe_device("Paired:", &pairing.paired[index], false);
	}
	for (size_t index = 0; index < pairing.found_count; index++) {
		describe_device("Found:", &pairing.found[index], true);
	}
}
