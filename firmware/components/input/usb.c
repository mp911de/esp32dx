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
#include "task-stacks.h"
#include "tusb.h"

enum {
	HUB_RESET_GPIO = 21,
	HUB_RESET_LOW_MS = 20,
	HUB_SETTLE_MS = 200,
	POLL_MS = 10,
	ROOT_PORT = 1,
	LEDS_UNSENT = 0x100,
	PS2_LED_BITS = 7,
	LED_BUFFER = 64,
	FEATURE_BUFFER = 128,
	MEDIA_INTERFACES = 4,
};

typedef struct {
	InputUsbDevice device;
	InputMedia media;
} MediaInterface;

static const char* const TAG = "input";
static const char* const SPEEDS[] = {"full", "low", "high"};

static SemaphoreHandle_t lock;
static InputSink sink;
static atomic_bool usb_ready;
static void (*startup_complete)(esp_err_t result);
static InputKeyboard keyboard;
static InputMouse mouse;
static InputUsbDevice keyboard_interface;
static InputUsbDevice mouse_interface;
static InputUsbDevice keyboard_pending;
static InputUsbDevice mouse_pending;
static InputKeyboardSetup keyboard_setup;
static MediaInterface media_interfaces[MEDIA_INTERFACES];
static atomic_uint leds;
static usb_phy_handle_t phy;
CFG_TUH_MEM_ALIGN static uint8_t led_report[LED_BUFFER];
CFG_TUH_MEM_ALIGN static uint8_t feature_report[FEATURE_BUFFER];
static const InputUsbDriver* registered_driver;
static InputUsbDevice driver_interface;

static uint64_t now_us(void) { return (uint64_t)esp_timer_get_time(); }

static bool interface_matches(InputUsbDevice interface, uint8_t address,
							  uint8_t index) {
	return interface.address == address && interface.index == index;
}

static const char* speed_name(unsigned speed) {
	return speed < sizeof(SPEEDS) / sizeof(SPEEDS[0]) ? SPEEDS[speed]
													  : "unknown";
}

static void merge_usb_key_event(void* context, int code, bool down) {
	input_merge_key_event(INPUT_SOURCE_USB, sink.key, context, code, down);
}

static void request_hid_report(uint8_t address, uint8_t index) {
	if (!tuh_hid_receive_report(address, index)) {
		ESP_LOGW(TAG, "USB report request at address %u, interface %u failed",
				 address, index);
	}
}

static void attach_keyboard(uint8_t address, uint8_t index, bool reports) {
	uint16_t vendor = 0;
	uint16_t product = 0;
	(void)tuh_vid_pid_get(address, &vendor, &product);
	xSemaphoreTake(lock, portMAX_DELAY);
	input_keyboard_start(&keyboard, (InputSink){.key = merge_usb_key_event,
												.media = sink.media,
												.context = sink.context});
	if (reports) {
		input_keyboard_layout(&keyboard, &keyboard_setup.layout);
	}
	keyboard_interface = (InputUsbDevice){address, index};
	xSemaphoreGive(lock);
	atomic_fetch_or(&leds, LEDS_UNSENT);
	ESP_LOGI(TAG,
			 "USB keyboard at address %u, interface %u, %s protocol, "
			 "%04x:%04x, %s: %s",
			 address, index, reports ? "report" : "boot", vendor, product,
			 input_keyboard_type_name(keyboard_setup.type),
			 keyboard_setup.reason);
	request_hid_report(address, index);
}

static MediaInterface* find_media_interface(uint8_t address, uint8_t index) {
	for (size_t slot = 0; slot < MEDIA_INTERFACES; slot++) {
		if (interface_matches(media_interfaces[slot].device, address, index)) {
			return &media_interfaces[slot];
		}
	}
	return NULL;
}

static bool attach_media(uint8_t address, uint8_t index,
						 const uint8_t* descriptor, uint16_t length) {
	InputMediaLayout layout;
	MediaInterface* slot = find_media_interface(0, 0);
	if (slot == NULL || descriptor == NULL ||
		!input_media_layout(&layout, descriptor, length)) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	input_media_start(&slot->media, sink.media, &layout);
	slot->device = (InputUsbDevice){address, index};
	xSemaphoreGive(lock);
	ESP_LOGI(TAG, "USB media keys at address %u, interface %u", address, index);
	return true;
}

static uint8_t take_report_id(const InputMediaLayout* layout,
							  const uint8_t** report, uint16_t* length) {
	if (!layout->numbered || *length == 0) {
		return 0;
	}
	(*length)--;
	return *(*report)++;
}

static void attach_mouse(uint8_t address, uint8_t index,
						 const InputMouseLayout* layout, bool parsed) {
	xSemaphoreTake(lock, portMAX_DELAY);
	input_mouse_start(&mouse, sink, layout);
	mouse_interface = (InputUsbDevice){address, index};
	xSemaphoreGive(lock);
	ESP_LOGI(TAG, "USB mouse at address %u, interface %u, %s protocol%s",
			 address, index, parsed ? "report" : "boot",
			 layout->wheel.size != 0 ? " with wheel" : "");
	request_hid_report(address, index);
}

static void log_ignored_interface(uint8_t address, uint8_t index,
								  const char* reason) {
	ESP_LOGI(TAG, "HID interface %u at address %u left alone: %s", index,
			 address, reason);
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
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

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_umount_cb(uint8_t daddr) {
	ESP_LOGI(TAG, "USB device at address %u removed", daddr);
}

static const InputUsbDriver* find_interface_driver(uint8_t address,
												   uint8_t index) {
	return driver_interface.address &&
				   interface_matches(driver_interface, address, index)
			   ? registered_driver
			   : NULL;
}

static bool bind_driver(uint8_t address, uint8_t index) {
	uint16_t vendor = 0;
	uint16_t product = 0;
	tuh_itf_info_t info;
	if (!registered_driver || driver_interface.address ||
		!tuh_vid_pid_get(address, &vendor, &product) ||
		registered_driver->vendor != vendor ||
		registered_driver->product != product ||
		!tuh_hid_itf_get_info(address, index, &info) ||
		registered_driver->interface != info.desc.bInterfaceNumber) {
		return false;
	}
	driver_interface = (InputUsbDevice){address, index};
	ESP_LOGI(TAG,
			 "HID interface %u at address %u goes to the driver for %04x:%04x",
			 index, address, vendor, product);
	registered_driver->attach(driver_interface);
	return true;
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx, const uint8_t* report_desc,
					  uint16_t desc_len) {
	if (bind_driver(dev_addr, idx)) {
		return;
	}
	const uint8_t protocol = tuh_hid_interface_protocol(dev_addr, idx);
	if (protocol == HID_ITF_PROTOCOL_KEYBOARD) {
		if (keyboard_interface.address != 0 || keyboard_pending.address != 0) {
			log_ignored_interface(dev_addr, idx,
								  "a keyboard is already in use");
			return;
		}
		InputDevice device = {.descriptor = report_desc, .length = desc_len};
		(void)tuh_vid_pid_get(dev_addr, &device.vendor, &device.product);
		input_keyboard_detect(&keyboard_setup, &device);
		const bool reports = keyboard_setup.protocol == INPUT_PROTOCOL_REPORT;
		if (tuh_hid_set_protocol(
				dev_addr, idx,
				reports ? HID_PROTOCOL_REPORT : HID_PROTOCOL_BOOT)) {
			keyboard_pending = (InputUsbDevice){dev_addr, idx};
		} else if (keyboard_setup.layout.typing) {
			attach_keyboard(dev_addr, idx, true);
		} else {
			log_ignored_interface(dev_addr, idx, "Set Protocol not sent");
		}
		return;
	}
	const bool mouse_used =
		mouse_interface.address != 0 || mouse_pending.address != 0;
	InputMouseLayout layout = input_boot_mouse;
	const bool is_mouse = report_desc != NULL &&
						  input_mouse_layout(&layout, report_desc, desc_len);
	const bool has_media = (is_mouse || protocol != HID_ITF_PROTOCOL_MOUSE) &&
						   attach_media(dev_addr, idx, report_desc, desc_len);
	if (is_mouse && !mouse_used) {
		attach_mouse(dev_addr, idx, &layout, true);
	} else if (has_media) {
		request_hid_report(dev_addr, idx);
	} else if (mouse_used) {
		log_ignored_interface(dev_addr, idx, "a mouse is already in use");
	} else if (protocol != HID_ITF_PROTOCOL_MOUSE) {
		log_ignored_interface(dev_addr, idx,
							  "neither a Boot protocol keyboard nor a mouse");
	} else if (tuh_hid_set_protocol(dev_addr, idx, HID_PROTOCOL_BOOT)) {
		mouse_pending = (InputUsbDevice){dev_addr, idx};
	} else {
		log_ignored_interface(dev_addr, idx, "Set Protocol not sent");
	}
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_set_protocol_complete_cb(uint8_t dev_addr, uint8_t idx,
									  uint8_t protocol) {
	if (interface_matches(keyboard_pending, dev_addr, idx)) {
		keyboard_pending = (InputUsbDevice){0};
		const bool boot = keyboard_setup.protocol == INPUT_PROTOCOL_BOOT &&
						  protocol == HID_PROTOCOL_BOOT;
		if (boot || keyboard_setup.layout.typing) {
			attach_keyboard(dev_addr, idx, !boot);
		} else {
			log_ignored_interface(dev_addr, idx,
								  "keyboard refused the Boot protocol");
		}
	} else if (interface_matches(mouse_pending, dev_addr, idx)) {
		mouse_pending = (InputUsbDevice){0};
		attach_mouse(dev_addr, idx, &input_boot_mouse, false);
	}
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
	const InputUsbDriver* driver = find_interface_driver(dev_addr, idx);
	if (driver != NULL) {
		driver_interface = (InputUsbDevice){0};
		driver->detach();
		return;
	}
	if (interface_matches(keyboard_pending, dev_addr, idx)) {
		keyboard_pending = (InputUsbDevice){0};
	}
	if (interface_matches(mouse_pending, dev_addr, idx)) {
		mouse_pending = (InputUsbDevice){0};
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	if (interface_matches(keyboard_interface, dev_addr, idx)) {
		input_keyboard_release(&keyboard);
		keyboard_interface = (InputUsbDevice){0};
		ESP_LOGI(TAG, "USB keyboard unplugged, held keys released");
	} else if (interface_matches(mouse_interface, dev_addr, idx)) {
		input_mouse_release(&mouse);
		mouse_interface = (InputUsbDevice){0};
		ESP_LOGI(TAG, "USB mouse unplugged, held buttons released");
	}
	MediaInterface* media = find_media_interface(dev_addr, idx);
	if (media != NULL) {
		*media = (MediaInterface){0};
	}
	xSemaphoreGive(lock);
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx,
								const uint8_t* report, uint16_t len) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool is_keyboard =
		interface_matches(keyboard_interface, dev_addr, idx);
	const bool is_mouse = interface_matches(mouse_interface, dev_addr, idx);
	MediaInterface* media = find_media_interface(dev_addr, idx);
	if (is_keyboard && keyboard.protocol == INPUT_PROTOCOL_REPORT) {
		const uint8_t id =
			take_report_id(&keyboard.media.layout, &report, &len);
		(void)input_keyboard_full_report(&keyboard, id, report, len, now_us());
	} else if (is_keyboard) {
		(void)input_keyboard_report(&keyboard, report, len, now_us());
	} else if (is_mouse) {
		input_mouse_report(&mouse, report, len, now_us());
	}
	if (media != NULL) {
		const uint8_t id = take_report_id(&media->media.layout, &report, &len);
		input_media_report(&media->media, id, report, len, now_us());
	}
	xSemaphoreGive(lock);
	if (is_keyboard || is_mouse || media != NULL) {
		request_hid_report(dev_addr, idx);
	}
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_set_report_complete_cb(uint8_t dev_addr, uint8_t idx,
									uint8_t report_id, uint8_t report_type,
									uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = find_interface_driver(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(NULL, len);
	} else if (len == 0) {
		ESP_LOGW(TAG, "USB keyboard LEDs at address %u, interface %u refused",
				 dev_addr, idx);
	}
}

// TinyUSB requires the callback name, clang-tidy the parameter names.
void tuh_hid_get_report_complete_cb(uint8_t dev_addr, uint8_t idx,
									uint8_t report_id, uint8_t report_type,
									uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = find_interface_driver(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(feature_report, len);
	}
}

bool input_usb_driver(const InputUsbDriver* driver) {
	if (registered_driver != NULL || driver == NULL) {
		return false;
	}
	registered_driver = driver;
	return true;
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

static void send_leds(InputUsbDevice target, uint8_t report_id) {
	const unsigned pending = atomic_fetch_and(&leds, ~(unsigned)LEDS_UNSENT);
	if ((pending & LEDS_UNSENT) == 0 || target.address == 0) {
		return;
	}
	const uint16_t size = report_id != 0 ? 2 : 1;
	led_report[0] = report_id;
	led_report[size - 1] = input_keyboard_leds(pending & PS2_LED_BITS);
	if (!tuh_hid_set_report(target.address, target.index, report_id,
							HID_REPORT_TYPE_OUTPUT, led_report, size)) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
	}
}

static void usb_host_task(void* unused) {
	(void)unused;
	for (;;) {
		(void)tuh_task_ext(POLL_MS, false);
		xSemaphoreTake(lock, portMAX_DELAY);
		input_keyboard_repeat(&keyboard, now_us());
		input_mouse_poll(&mouse, now_us());
		for (size_t slot = 0; slot < MEDIA_INTERFACES; slot++) {
			input_media_repeat(&media_interfaces[slot].media, now_us());
		}
		const InputUsbDevice target = keyboard_interface;
		const uint8_t report_id = keyboard.media.layout.typing_report;
		xSemaphoreGive(lock);
		send_leds(target, report_id);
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

static esp_err_t start_host(void) {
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
		xTaskCreatePinnedToCore(usb_host_task, "usb host", STACK_USB_HOST, NULL,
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

static void start_usb(void* unused) {
	(void)unused;
	const esp_err_t result = start_host();
	atomic_store(&usb_ready, result == ESP_OK);
	startup_complete(result);
	vTaskDelete(NULL);
}

void input_usb_start(InputSink target, void (*complete)(esp_err_t result)) {
	sink = target;
	startup_complete = complete;
	if (xTaskCreatePinnedToCore(start_usb, "usb start", STACK_USB_START, NULL,
								uxTaskPriorityGet(NULL), NULL,
								CORE_DEVICES) != pdPASS) {
		complete(ESP_ERR_NO_MEM);
	}
}

void input_usb_leds(unsigned ps2_leds) {
	if (!atomic_load(&usb_ready)) {
		return;
	}
	atomic_store(&leds, (ps2_leds & PS2_LED_BITS) | LEDS_UNSENT);
}

size_t input_usb_status(char* text, size_t capacity) {
	if (!atomic_load(&usb_ready)) {
		const int length = snprintf(text, capacity, "USB input unavailable.");
		return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool keys = keyboard_interface.address != 0;
	const bool pointer = mouse_interface.address != 0;
	xSemaphoreGive(lock);
	const int length = snprintf(text, capacity, "USB keyboard %s. Mouse %s.",
								keys ? "connected" : "absent",
								pointer ? "connected" : "absent");
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

bool input_usb_keyboard(void) {
	return atomic_load(&usb_ready) && keyboard_interface.address != 0;
}
