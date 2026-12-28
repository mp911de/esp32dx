#pragma once
#include <stddef.h>
#include <stdint.h>

void device_chip_description(char* text, size_t capacity);
void device_banner(void);
void device_display_status_print(void* context);
void device_console_status_print(void* context);
void device_usb_status_print(void* context);
size_t device_status_json(char* json, size_t capacity);
void device_announce(uint16_t port);
size_t device_usb_table_json(char* json, size_t capacity);
