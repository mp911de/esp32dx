#pragma once
#include <stddef.h>

void device_chip_description(char* text, size_t capacity);
void device_banner(void);
void device_display_status(void* context);
void device_console_status(void* context);
void device_usb_status(void* context);
size_t device_status(char* json, size_t capacity);
size_t device_usb_table(char* json, size_t capacity);
