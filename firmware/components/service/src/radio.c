#include "radio.h"

#include <stdio.h>

#include "internal.h"

static void describe_wifi(void) {
	ServiceWifiStatus wifi = {0};
	service_port_wifi_status(&wifi);
	switch (wifi.state) {
		case SERVICE_WIFI_ABSENT:
			service_console_printf("Wi-Fi off: no Radio module.");
			break;
		case SERVICE_WIFI_SETUP:
			service_console_printf(
				"Wi-Fi not joined. Join the network %s to choose one.",
				wifi.setup_network);
			break;
		case SERVICE_WIFI_JOINING:
			service_console_printf("Wi-Fi joining %s.", wifi.ssid);
			break;
		case SERVICE_WIFI_JOINED:
			service_console_printf("Wi-Fi joined %s. Address %s.", wifi.ssid,
								   wifi.address);
			break;
		case SERVICE_WIFI_FAILED:
			service_console_printf("Wi-Fi failed: %s", wifi.error != NULL
														   ? wifi.error
														   : "unknown.");
			break;
	}
	if (wifi.state != SERVICE_WIFI_ABSENT) {
		service_console_printf("Setup network %s %s.", wifi.setup_network,
							   wifi.setup_open ? "open" : "closed");
	}
}

static void describe_device(const char* list, const PairingDevice* device,
							bool found) {
	char address[PAIRING_ADDRESS_TEXT];
	pairing_address_text(device->address, address);
	const char* name = device->name[0] != '\0' ? device->name : "unnamed";
	if (found) {
		service_console_printf("%s %s, %s, %s, signal %d dBm.", list, address,
							   name, pairing_kind_name(device->kind),
							   device->signal);
	} else {
		service_console_printf(
			"%s %s, %s, %s, %s%s.", list, address, name,
			pairing_kind_name(device->kind),
			device->connected ? "connected" : "not connected",
			device->unreadable ? ", keys unreadable" : "");
	}
}

void service_radio_describe(void) {
	describe_wifi();
	Pairing pairing;
	radio_bluetooth_status(&pairing);
	char sentence[PAIRING_SENTENCE];
	(void)pairing_sentence(&pairing, sentence, sizeof(sentence));
	service_console_printf("Bluetooth %s: %s",
						   pairing_state_name(pairing.state), sentence);
	if (pairing.paired_count == 0) {
		service_console_printf("Paired: none.");
	}
	for (size_t index = 0; index < pairing.paired_count; index++) {
		describe_device("Paired:", &pairing.paired[index], false);
	}
	for (size_t index = 0; index < pairing.found_count; index++) {
		describe_device("Found:", &pairing.found[index], true);
	}
}
