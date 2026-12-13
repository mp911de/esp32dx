#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_bit_defs.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "input_usb.h"
#include "priority.h"
#include "soc/usb_dwc_struct.h"
#include "tusb.h"

enum {
	HUB_RESET_GPIO = 21,
	HUB_RESET_LOW_MS = 20,
	HUB_SETTLE_MS = 200,
	POLL_MS = 10,
	TASK_STACK = 4096,
	ROOT_PORT = 1,
	LEDS_UNSENT = 0x100,
	PS2_LED_BITS = 7,
	LED_BUFFER = 64,
	FEATURE_BUFFER = 128,
	DRIVERS = 4,
};

typedef InputUsbDevice Interface;

static const char* const TAG = "input";
static const char* const SPEEDS[] = {"full", "low", "high"};

static SemaphoreHandle_t lock;
static InputSink sink;
static InputKeyboard keyboard;
static InputMouse mouse;
static Interface keyboard_interface;
static Interface mouse_interface;
static Interface keyboard_pending;
static Interface mouse_pending;
static atomic_uint leds;
static usb_phy_handle_t phy;
CFG_TUH_MEM_ALIGN static uint8_t led_report[LED_BUFFER];
CFG_TUH_MEM_ALIGN static uint8_t feature_report[FEATURE_BUFFER];
static const InputUsbDriver* drivers[DRIVERS];
static Interface driven[DRIVERS];

static uint64_t now_us(void) { return (uint64_t)esp_timer_get_time(); }

static bool same(Interface interface, uint8_t address, uint8_t index) {
	return interface.address == address && interface.index == index;
}

static const char* speed_name(unsigned speed) {
	return speed < sizeof(SPEEDS) / sizeof(SPEEDS[0]) ? SPEEDS[speed]
													  : "unknown";
}

static void held_key(void* context, int code, bool down) {
	input_held_key(INPUT_SOURCE_USB, sink.key, context, code, down);
}

static void receive(uint8_t address, uint8_t index) {
	if (!tuh_hid_receive_report(address, index)) {
		ESP_LOGW(TAG, "USB report request at address %u, interface %u failed",
				 address, index);
	}
}

static void attach_keyboard(uint8_t address, uint8_t index) {
	xSemaphoreTake(lock, portMAX_DELAY);
	input_keyboard_start(&keyboard,
						 (InputSink){.key = held_key, .context = sink.context});
	input_keyboard_protocol(&keyboard, INPUT_PROTOCOL_BOOT);
	keyboard_interface = (Interface){address, index};
	xSemaphoreGive(lock);
	atomic_fetch_or(&leds, LEDS_UNSENT);
	ESP_LOGI(TAG, "USB keyboard at address %u, interface %u", address, index);
	receive(address, index);
}

static void attach_mouse(uint8_t address, uint8_t index,
						 const InputMouseLayout* layout, bool parsed) {
	xSemaphoreTake(lock, portMAX_DELAY);
	input_mouse_start(&mouse, sink, layout);
	mouse_interface = (Interface){address, index};
	xSemaphoreGive(lock);
	ESP_LOGI(TAG, "USB mouse at address %u, interface %u, %s protocol%s",
			 address, index, parsed ? "report" : "boot",
			 layout->wheel.size != 0 ? " with wheel" : "");
	receive(address, index);
}

static void left_alone(uint8_t address, uint8_t index, const char* reason) {
	ESP_LOGI(TAG, "HID interface %u at address %u left alone: %s", index,
			 address, reason);
}

void tuh_mount_cb(uint8_t daddr) {
	uint16_t vendor = 0;
	uint16_t product = 0;
	tuh_bus_info_t bus = {0};
	(void)tuh_vid_pid_get(daddr, &vendor, &product);
	(void)tuh_bus_info_get(daddr, &bus);
	ESP_LOGI(TAG,
			 "USB device %04x:%04x at address %u, %s speed, hub %u port %u",
			 vendor, product, daddr, speed_name(bus.speed), bus.hub_addr,
			 bus.hub_port);
}

void tuh_umount_cb(uint8_t daddr) {
	ESP_LOGI(TAG, "USB device at address %u removed", daddr);
}

static const InputUsbDriver* driver_of(uint8_t address, uint8_t index) {
	for (int slot = 0; slot < DRIVERS; slot++) {
		if (drivers[slot] != NULL && same(driven[slot], address, index)) {
			return drivers[slot];
		}
	}
	return NULL;
}

static bool drive(uint8_t address, uint8_t index) {
	uint16_t vendor = 0;
	uint16_t product = 0;
	tuh_itf_info_t info;
	if (!tuh_vid_pid_get(address, &vendor, &product) ||
		!tuh_hid_itf_get_info(address, index, &info)) {
		return false;
	}
	for (int slot = 0; slot < DRIVERS; slot++) {
		const InputUsbDriver* driver = drivers[slot];
		if (driver != NULL && driven[slot].address == 0 &&
			driver->vendor == vendor && driver->product == product &&
			driver->interface == info.desc.bInterfaceNumber) {
			driven[slot] = (Interface){address, index};
			ESP_LOGI(TAG,
					 "HID interface %u at address %u goes to the driver for "
					 "%04x:%04x",
					 index, address, vendor, product);
			driver->attach(driven[slot]);
			return true;
		}
	}
	return false;
}

void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, const uint8_t* report_desc,
					  uint16_t desc_len) {
	if (drive(dev_addr, idx)) {
		return;
	}
	const uint8_t protocol = tuh_hid_interface_protocol(dev_addr, idx);
	if (protocol == HID_ITF_PROTOCOL_KEYBOARD) {
		if (keyboard_interface.address != 0 || keyboard_pending.address != 0) {
			left_alone(dev_addr, idx, "a keyboard is already in use");
		} else if (tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_BOOT)) {
			keyboard_pending = (Interface){dev_addr, idx};
		} else {
			left_alone(dev_addr, idx, "Set Protocol not sent");
		}
		return;
	}
	if (mouse_interface.address != 0 || mouse_pending.address != 0) {
		left_alone(dev_addr, idx, "a mouse is already in use");
		return;
	}
	InputMouseLayout layout = input_boot_mouse;
	if (report_desc != NULL &&
		input_mouse_layout(&layout, report_desc, desc_len)) {
		attach_mouse(dev_addr, idx, &layout, true);
	} else if (protocol != HID_ITF_PROTOCOL_MOUSE) {
		left_alone(dev_addr, idx,
				   "neither a Boot protocol keyboard nor a mouse");
	} else if (tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_BOOT)) {
		mouse_pending = (Interface){dev_addr, idx};
	} else {
		left_alone(dev_addr, idx, "Set Protocol not sent");
	}
}

void tuh_hid_set_protocol_complete_cb(uint8_t dev_addr, uint8_t idx,
									  uint8_t protocol) {
	if (same(keyboard_pending, dev_addr, idx)) {
		keyboard_pending = (Interface){0};
		if (protocol == HID_PROTOCOL_BOOT) {
			attach_keyboard(dev_addr, idx);
		} else {
			left_alone(dev_addr, idx, "keyboard refused the Boot protocol");
		}
	} else if (same(mouse_pending, dev_addr, idx)) {
		mouse_pending = (Interface){0};
		attach_mouse(dev_addr, idx, &input_boot_mouse, false);
	}
}

void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
	for (int slot = 0; slot < DRIVERS; slot++) {
		if (drivers[slot] != NULL && same(driven[slot], dev_addr, idx)) {
			driven[slot] = (Interface){0};
			drivers[slot]->detach();
			return;
		}
	}
	if (same(keyboard_pending, dev_addr, idx)) {
		keyboard_pending = (Interface){0};
	}
	if (same(mouse_pending, dev_addr, idx)) {
		mouse_pending = (Interface){0};
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	if (same(keyboard_interface, dev_addr, idx)) {
		input_keyboard_release(&keyboard);
		keyboard_interface = (Interface){0};
		ESP_LOGI(TAG, "USB keyboard unplugged, held keys released");
	} else if (same(mouse_interface, dev_addr, idx)) {
		input_mouse_release(&mouse);
		mouse_interface = (Interface){0};
		ESP_LOGI(TAG, "USB mouse unplugged, held buttons released");
	}
	xSemaphoreGive(lock);
}

void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx,
								const uint8_t* report, uint16_t len) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool is_keyboard = same(keyboard_interface, dev_addr, idx);
	const bool is_mouse = same(mouse_interface, dev_addr, idx);
	if (is_keyboard) {
		(void)input_keyboard_report(&keyboard, report, len, now_us());
	} else if (is_mouse) {
		input_mouse_report(&mouse, report, len, now_us());
	}
	xSemaphoreGive(lock);
	if (is_keyboard || is_mouse) {
		receive(dev_addr, idx);
	}
}

void tuh_hid_set_report_complete_cb(uint8_t dev_addr, uint8_t idx,
									uint8_t report_id, uint8_t report_type,
									uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = driver_of(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(NULL, len);
	} else if (len == 0) {
		ESP_LOGW(TAG, "USB keyboard LEDs at address %u, interface %u refused",
				 dev_addr, idx);
	}
}

void tuh_hid_get_report_complete_cb(uint8_t dev_addr, uint8_t idx,
									uint8_t report_id, uint8_t report_type,
									uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = driver_of(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(feature_report, len);
	}
}

bool input_usb_driver(const InputUsbDriver* driver) {
	for (int slot = 0; slot < DRIVERS; slot++) {
		if (drivers[slot] == NULL) {
			drivers[slot] = driver;
			return true;
		}
	}
	return false;
}

bool input_usb_feature_write(InputUsbDevice device, const uint8_t* report,
							 size_t size) {
	if (size > sizeof(feature_report)) {
		return false;
	}
	memcpy(feature_report, report, size);
	return tuh_hid_set_report(device.address, device.index, 0,
							  HID_REPORT_TYPE_FEATURE, feature_report,
							  (uint16_t)size);
}

bool input_usb_feature_read(InputUsbDevice device, size_t size) {
	return size <= sizeof(feature_report) &&
		   tuh_hid_get_report(device.address, device.index, 0,
							  HID_REPORT_TYPE_FEATURE, feature_report,
							  (uint16_t)size);
}

static void send_leds(Interface target) {
	const unsigned pending = atomic_fetch_and(&leds, ~(unsigned)LEDS_UNSENT);
	if ((pending & LEDS_UNSENT) == 0 || target.address == 0) {
		return;
	}
	led_report[0] = input_keyboard_leds(pending & PS2_LED_BITS);
	if (!tuh_hid_set_report(target.address, target.index, 0,
							HID_REPORT_TYPE_OUTPUT, led_report, 1)) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
	}
}

static void host(void* unused) {
	(void)unused;
	for (;;) {
		(void)tuh_task_ext(POLL_MS, false);
		xSemaphoreTake(lock, portMAX_DELAY);
		input_keyboard_poll(&keyboard, now_us());
		input_mouse_poll(&mouse, now_us());
		const Interface target = keyboard_interface;
		xSemaphoreGive(lock);
		send_leds(target);
	}
}

static esp_err_t reset_hub(void) {
	const gpio_config_t pin = {.pin_bit_mask = BIT64(HUB_RESET_GPIO),
							   .mode = GPIO_MODE_OUTPUT};
	ESP_RETURN_ON_ERROR(gpio_config(&pin), TAG, "USB hub reset GPIO");
	ESP_RETURN_ON_ERROR(gpio_set_level(HUB_RESET_GPIO, 0), TAG,
						"USB hub reset low");
	vTaskDelay(pdMS_TO_TICKS(HUB_RESET_LOW_MS));
	ESP_RETURN_ON_ERROR(gpio_set_level(HUB_RESET_GPIO, 1), TAG,
						"USB hub reset high");
	vTaskDelay(pdMS_TO_TICKS(HUB_SETTLE_MS));
	return ESP_OK;
}

esp_err_t input_usb_start(InputKey* key, InputMove* move, void* context) {
	sink = (InputSink){.key = key, .mouse = move, .context = context};
	lock = xSemaphoreCreateMutex();
	ESP_RETURN_ON_FALSE(lock != NULL, ESP_ERR_NO_MEM, TAG, "input lock");
	ESP_RETURN_ON_ERROR(reset_hub(), TAG, "USB hub reset");
	const usb_phy_config_t phy_config = {.controller = USB_PHY_CTRL_OTG,
										 .target = USB_PHY_TARGET_UTMI,
										 .otg_mode = USB_OTG_MODE_HOST,
										 .otg_speed = USB_PHY_SPEED_UNDEFINED};
	ESP_RETURN_ON_ERROR(usb_new_phy(&phy_config, &phy), TAG, "USB PHY");
	const tusb_rhport_init_t root = {.role = TUSB_ROLE_HOST,
									 .speed = TUSB_SPEED_HIGH};
	ESP_RETURN_ON_FALSE(tusb_init(ROOT_PORT, &root), ESP_FAIL, TAG, "USB host");
	ESP_RETURN_ON_FALSE(
		xTaskCreatePinnedToCore(host, "usb host", TASK_STACK, NULL,
								PRIORITY_USB, NULL, CORE_DEVICES) == pdPASS,
		ESP_ERR_NO_MEM, TAG, "USB host task");
	ESP_LOGI(TAG,
			 "USB host on the high-speed controller at high speed, split "
			 "transactions through hubs. High-speed PHY type %u, full-speed "
			 "PHY type %u",
			 (unsigned)USB_DWC_HS.ghwcfg2_reg.hsphytype,
			 (unsigned)USB_DWC_HS.ghwcfg2_reg.fsphytype);
	return ESP_OK;
}

void input_usb_leds(unsigned ps2_leds) {
	atomic_store(&leds, (ps2_leds & PS2_LED_BITS) | LEDS_UNSENT);
}

size_t input_usb_status(char* text, size_t capacity) {
	bool keys = false;
	bool pointer = false;
	if (lock != NULL) {
		xSemaphoreTake(lock, portMAX_DELAY);
		keys = keyboard_interface.address != 0;
		pointer = mouse_interface.address != 0;
		xSemaphoreGive(lock);
	}
	const int length = snprintf(text, capacity, "USB keyboard %s. Mouse %s.",
								keys ? "connected" : "absent",
								pointer ? "connected" : "absent");
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

bool input_usb_keyboard(void) { return keyboard_interface.address != 0; }
