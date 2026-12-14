#include "wifi.h"

void wifi_start(void) {}

bool wifi_setup_redirect_url(int socket, char* url, size_t capacity) {
	(void)socket;
	(void)url;
	(void)capacity;
	return false;
}

void wifi_status(WifiStatus* status) { status->state = WIFI_ABSENT; }

size_t wifi_scan(WifiNetwork* networks, size_t capacity) {
	(void)networks;
	(void)capacity;
	return 0;
}

bool wifi_join(const char* ssid, const char* password) {
	(void)ssid;
	(void)password;
	return false;
}

void wifi_forget(void) {}
