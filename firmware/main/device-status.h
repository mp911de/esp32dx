#pragma once
#include <stddef.h>

void device_display_status(void* context);
void device_console_status(void* context);
size_t device_status(char* json, size_t capacity);
