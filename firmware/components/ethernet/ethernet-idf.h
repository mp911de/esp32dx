#ifndef ESP386DX_ETHERNET_IDF_H
#define ESP386DX_ETHERNET_IDF_H

#include "esp_err.h"
#include "ethernet.h"

esp_err_t ethernet_device_start(Ethernet** output);
size_t ethernet_device_status(char* json, size_t capacity);

#endif
