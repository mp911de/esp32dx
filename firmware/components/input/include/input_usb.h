#ifndef ESP386DX_INPUT_USB_H
#define ESP386DX_INPUT_USB_H

#include "esp_err.h"
#include "input.h"
#include "usb-devices.h"

typedef struct {
	uint8_t address;
	uint8_t index;
} InputUsbDevice;

typedef struct {
	uint16_t vendor;
	uint16_t product;
	uint8_t interface;
	void (*attach)(InputUsbDevice device);
	void (*detach)(void);
	void (*poll)(uint64_t time_us);
	void (*transferred)(const uint8_t* reply, size_t size, uint64_t time_us);
} InputUsbDriver;

void input_usb_start(InputSink target, void (*complete)(esp_err_t result));
bool input_usb_driver(const InputUsbDriver* driver);
bool input_usb_feature_write(InputUsbDevice device, const uint8_t* report,
							 size_t size);
bool input_usb_feature_read(InputUsbDevice device, size_t size);
void input_usb_leds(unsigned ps2_leds);
size_t input_usb_status(char* text, size_t capacity);
bool input_usb_keyboard(void);
bool input_usb_devices(UsbDevice list[USB_DEVICES]);

#endif
