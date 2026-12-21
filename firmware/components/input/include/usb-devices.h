#ifndef ESP386DX_USB_DEVICES_H
#define ESP386DX_USB_DEVICES_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	USB_DEVICES = 16,
	USB_DEVICES_NAME = 48,
	USB_DEVICES_LINE = 224,
	USB_NAMES_BUFFER = 128,
};

typedef enum {
	USB_KIND_HUB = 1,
	USB_KIND_KEYBOARD = 2,
	USB_KIND_MOUSE = 4,
	USB_KIND_STORAGE = 8,
} UsbKind;

typedef struct {
	const char* speed;
	uint16_t vendor;
	uint16_t product;
	uint16_t milliamps;
	uint8_t hub;
	uint8_t port;
	uint8_t kinds;
	uint8_t maker_string;
	uint8_t model_string;
	bool used;
	char maker[USB_DEVICES_NAME];
	char model[USB_DEVICES_NAME];
} UsbDevice;

typedef struct {
	unsigned waiting;
	uint16_t language;
	uint8_t address;
	uint8_t string;
	uint8_t asked;
	uint8_t received;
	uint8_t step;
	bool pending;
	bool broken;
} UsbNames;

const char* usb_speed_name(unsigned speed);
void usb_device_configuration(UsbDevice* device, const uint8_t* descriptor,
							  size_t length);
void usb_device_text(char text[USB_DEVICES_NAME], const uint8_t* descriptor,
					 size_t length);

void usb_names_add(UsbNames* names, uint8_t address);
void usb_names_remove(UsbNames* names, uint8_t address);
bool usb_names_next(UsbNames* names, UsbDevice list[USB_DEVICES],
					const uint8_t descriptor[USB_NAMES_BUFFER]);
void usb_names_sent(UsbNames* names, bool sent);
void usb_names_received(UsbNames* names, size_t length, bool broken);

size_t usb_devices_json(const UsbDevice list[USB_DEVICES], bool ready,
						char* json, size_t capacity);
void usb_devices_print(const UsbDevice list[USB_DEVICES], bool ready,
					   void (*print)(const char* line));

#endif
