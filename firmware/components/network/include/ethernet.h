#ifndef ESP386DX_ETHERNET_H
#define ESP386DX_ETHERNET_H

#include "bridge.h"
#include "esp_err.h"

Bridge* ethernet_device_start(void (*complete)(esp_err_t result));
typedef struct {
	bool ready;
	bool link;
	bool has_address;
	char address[16];
} EthernetStatus;

EthernetStatus ethernet_device_address(void);
size_t ethernet_device_status(char* json, size_t capacity);

#endif
