#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "wifi.h"

enum { JOIN_MS = 1500, PASSWORD_MIN = 8 };

static const WifiNetwork NEARBY[] = {
	{"Workshop", -48, true},
	{"Attic", -66, true},
	{"Garden \"shed\"", -79, true},
	{"Cafe open", -70, false},
};
static const char* const SETUP_NETWORK = "esp386dx-setup";
static const char* const REFUSED_PASSWORD = "wrong-password";

static WifiState state = WIFI_SETUP;
static char joined[WIFI_SSID];
static bool refused;
static TickType_t started;

void wifi_start(void) {}

bool wifi_setup_redirect_url(int socket, char* url, size_t capacity) {
	(void)socket;
	(void)url;
	(void)capacity;
	return false;
}

void wifi_status(WifiStatus* status) {
	if (state == WIFI_JOINING &&
		xTaskGetTickCount() - started >= pdMS_TO_TICKS(JOIN_MS)) {
		state = refused ? WIFI_FAILED : WIFI_JOINED;
	}
	status->state = state;
	(void)snprintf(status->mac, sizeof(status->mac), "%s", "30:ED:A0:12:34:56");
	(void)snprintf(status->setup_network, sizeof(status->setup_network), "%s",
				   SETUP_NETWORK);
	if (state != WIFI_SETUP) {
		(void)snprintf(status->ssid, sizeof(status->ssid), "%s", joined);
	}
	if (state == WIFI_JOINED) {
		(void)snprintf(status->address, sizeof(status->address), "%s",
					   "192.168.1.86");
		(void)snprintf(status->gateway, sizeof(status->gateway), "%s",
					   "192.168.1.1");
		status->signal = -58;
		status->channel = 6;
	}
	if (state == WIFI_FAILED) {
		status->disconnect_reason = 202;
		status->error = "Authentication failed";
	}
}

size_t wifi_scan(WifiNetwork* networks, size_t capacity) {
	const size_t count = sizeof(NEARBY) / sizeof(NEARBY[0]);
	const size_t copied = count < capacity ? count : capacity;
	memcpy(networks, NEARBY, copied * sizeof(NEARBY[0]));
	return copied;
}

bool wifi_join(const char* ssid, const char* password) {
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
	state = WIFI_JOINING;
	return true;
}

void wifi_forget(void) {
	state = WIFI_SETUP;
	joined[0] = '\0';
}
