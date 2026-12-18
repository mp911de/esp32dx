#pragma once

#include <stdbool.h>
#include <stddef.h>

typedef enum {
	WIFI_ABSENT,
	WIFI_SETUP,
	WIFI_JOINING,
	WIFI_JOINED,
	WIFI_FAILED
} WifiState;

enum { WIFI_SSID = 33, WIFI_PASSWORD = 64 };

typedef struct {
	WifiState state;
	char ssid[WIFI_SSID];
	char address[16];
	char gateway[16];
	char mac[18];
	int signal;
	unsigned char channel;
	char setup_network[WIFI_SSID];
	bool setup_open;
	unsigned char disconnect_reason;
	const char* error;
} WifiStatus;

typedef struct {
	char ssid[WIFI_SSID];
	int signal;
	bool secured;
} WifiNetwork;

void wifi_start(void);
bool wifi_setup_redirect_url(int socket, char* url, size_t capacity);
void wifi_status(WifiStatus* status);
size_t wifi_scan(WifiNetwork* networks, size_t capacity);
bool wifi_join(const char* ssid, const char* password);
void wifi_forget(void);
