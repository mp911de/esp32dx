#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"

enum { JOIN_MS = 1500, PASSWORD_MIN = 8 };

static const ServiceWifiNetwork NEARBY[] = {
	{"Workshop", -48, true},
	{"Attic", -66, true},
	{"Garden \"shed\"", -79, true},
	{"Cafe open", -70, false},
};
static const char* const SETUP_NETWORK = "esp386dx-setup";
static const char* const REFUSED_PASSWORD = "wrong-password";

static ServiceWifiState state = SERVICE_WIFI_SETUP;
static char joined[SERVICE_WIFI_SSID];
static bool refused;
static TickType_t started;

void service_port_wifi_start(void) {}

bool service_port_wifi_portal(int socket, char* url, size_t capacity) {
	(void)socket;
	(void)url;
	(void)capacity;
	return false;
}

void service_port_wifi_status(ServiceWifiStatus* status) {
	if (state == SERVICE_WIFI_JOINING &&
		xTaskGetTickCount() - started >= pdMS_TO_TICKS(JOIN_MS)) {
		state = refused ? SERVICE_WIFI_FAILED : SERVICE_WIFI_JOINED;
	}
	status->state = state;
	(void)snprintf(status->setup_network, sizeof(status->setup_network), "%s",
				   SETUP_NETWORK);
	if (state != SERVICE_WIFI_SETUP) {
		(void)snprintf(status->ssid, sizeof(status->ssid), "%s", joined);
	}
	if (state == SERVICE_WIFI_JOINED) {
		(void)snprintf(status->address, sizeof(status->address), "%s",
					   "192.168.1.86");
	}
	if (state == SERVICE_WIFI_FAILED) {
		status->error = "The network did not accept the password.";
	}
}

size_t service_port_wifi_scan(ServiceWifiNetwork* networks, size_t capacity) {
	const size_t count = sizeof(NEARBY) / sizeof(NEARBY[0]);
	const size_t copied = count < capacity ? count : capacity;
	memcpy(networks, NEARBY, copied * sizeof(NEARBY[0]));
	return copied;
}

bool service_port_wifi_join(const char* ssid, const char* password) {
	bool secured = true;
	for (size_t index = 0; index < sizeof(NEARBY) / sizeof(NEARBY[0]);
		 index++) {
		if (strcmp(NEARBY[index].ssid, ssid) == 0) {
			secured = NEARBY[index].secured;
		}
	}
	if (secured && strlen(password) < PASSWORD_MIN) {
		return false;
	}
	(void)snprintf(joined, sizeof(joined), "%s", ssid);
	refused = strcmp(password, REFUSED_PASSWORD) == 0;
	started = xTaskGetTickCount();
	state = SERVICE_WIFI_JOINING;
	return true;
}

void service_port_wifi_forget(void) {
	state = SERVICE_WIFI_SETUP;
	joined[0] = '\0';
}
