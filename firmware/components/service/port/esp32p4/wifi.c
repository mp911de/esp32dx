#include "internal.h"

void service_port_wifi_start(void) {}

bool service_port_wifi_portal(int socket, char* url, size_t capacity) {
	(void)socket;
	(void)url;
	(void)capacity;
	return false;
}

void service_port_wifi_status(ServiceWifiStatus* status) {
	status->state = SERVICE_WIFI_ABSENT;
}

size_t service_port_wifi_scan(ServiceWifiNetwork* networks, size_t capacity) {
	(void)networks;
	(void)capacity;
	return 0;
}

bool service_port_wifi_join(const char* ssid, const char* password) {
	(void)ssid;
	(void)password;
	return false;
}

void service_port_wifi_forget(void) {}
