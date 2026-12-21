#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "esp_attr.h"
#include "esp_bit_defs.h"
#include "esp_check.h"
#include "esp_log.h"
#include "esp_private/usb_phy.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "input_usb.h"
#include "optical.h"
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
	NAMES_QUIET_US = 500000,
};

_Static_assert(USB_DEVICES == CFG_TUH_DEVICE_MAX + CFG_TUH_HUB,
			   "the device list has one entry for each USB address");

typedef struct {
	InputUsbDevice device;
	InputMedia media;
} MediaInterface;

static const char* const TAG = "input";

static SemaphoreHandle_t lock;
static InputSink sink;
static atomic_bool usb_ready;
static void (*startup_complete)(esp_err_t result);
static InputKeyboard keyboard;
static InputMouse mouse;
static InputUsbDevice keyboard_interface;
static InputUsbDevice mouse_interface;
static uint16_t keyboard_vendor;
static uint16_t mouse_vendor;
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
EXT_RAM_BSS_ATTR static UsbDevice devices[USB_DEVICES];
static unsigned known_devices;
static uint64_t bus_changed_at;
static UsbNames names;
CFG_TUH_MEM_ALIGN static uint8_t name_descriptor[USB_NAMES_BUFFER];

static uint64_t now_us(void) { return (uint64_t)esp_timer_get_time(); }

static bool interface_matches(InputUsbDevice interface, uint8_t address,
							  uint8_t index) {
	return interface.address == address && interface.index == index;
}

static void merge_usb_key_event(void* context, int code, bool down) {
	input_merge_key_event(INPUT_SOURCE_USB, sink.key, context, code, down);
}

static void merge_usb_mouse_event(void* context, int dx, int dy, int wheel,
								  unsigned buttons) {
	input_merge_mouse_event(INPUT_SOURCE_USB, sink.mouse, context, dx, dy,
							wheel, buttons);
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
	keyboard_vendor = vendor;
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
	uint16_t vendor = 0, product = 0;
	(void)tuh_vid_pid_get(address, &vendor, &product);
	xSemaphoreTake(lock, portMAX_DELAY);
	mouse_vendor = vendor;
	input_mouse_start(
		&mouse,
		(InputSink){.mouse = merge_usb_mouse_event, .context = sink.context},
		layout);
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

void esp386_tuh_mount_cb(uint8_t daddr) {
	uint16_t vendor = 0;
	uint16_t product = 0;
	tuh_bus_info_t bus = {0};
	(void)tuh_vid_pid_get(daddr, &vendor, &product);
	(void)tuh_bus_info_get(daddr, &bus);
	ESP_LOGI(TAG,
			 "USB device %04x:%04x at address %u, %s speed, hub %u port %u",
			 vendor, product, daddr, usb_speed_name(bus.speed), bus.hub_addr,
			 bus.hub_port);
	optical_attach(daddr);
}

void esp386_tuh_umount_cb(uint8_t daddr) {
	optical_detach(daddr);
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

void esp386_tuh_hid_mount_cb(uint8_t dev_addr, uint8_t idx,
							 const uint8_t* report_desc, uint16_t desc_len) {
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

void esp386_tuh_hid_set_protocol_complete_cb(uint8_t dev_addr, uint8_t idx,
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

void esp386_tuh_hid_umount_cb(uint8_t dev_addr, uint8_t idx) {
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

void esp386_tuh_hid_report_received_cb(uint8_t dev_addr, uint8_t idx,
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

void esp386_tuh_hid_set_report_complete_cb(uint8_t dev_addr, uint8_t idx,
										   uint8_t report_id,
										   uint8_t report_type, uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = find_interface_driver(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(NULL, len, now_us());
	} else if (len == 0) {
		ESP_LOGW(TAG, "USB keyboard LEDs at address %u, interface %u refused",
				 dev_addr, idx);
	}
}

void esp386_tuh_hid_get_report_complete_cb(uint8_t dev_addr, uint8_t idx,
										   uint8_t report_id,
										   uint8_t report_type, uint16_t len) {
	(void)report_id;
	(void)report_type;
	const InputUsbDriver* driver = find_interface_driver(dev_addr, idx);
	if (driver != NULL) {
		driver->transferred(feature_report, len, now_us());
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

bool esp386_tuh_enum_descriptor_configuration_cb(
	uint8_t daddr, uint8_t cfg_index,
	const tusb_desc_configuration_t* desc_config) {
	(void)cfg_index;
	known_devices &= ~(1U << (daddr - 1));
	usb_names_remove(&names, daddr);
	xSemaphoreTake(lock, portMAX_DELAY);
	devices[daddr - 1] = (UsbDevice){0};
	usb_device_configuration(&devices[daddr - 1], (const uint8_t*)desc_config,
							 desc_config->wTotalLength);
	xSemaphoreGive(lock);
	return true;
}

static void list_device(uint8_t address) {
	UsbDevice* device = &devices[address - 1];
	tuh_bus_info_t bus = {0};
	tusb_desc_device_t descriptor = {0};
	(void)tuh_bus_info_get(address, &bus);
	(void)tuh_descriptor_get_device_local(address, &descriptor);
	xSemaphoreTake(lock, portMAX_DELAY);
	device->vendor = descriptor.idVendor;
	device->product = descriptor.idProduct;
	device->hub = bus.hub_addr;
	device->port = bus.hub_port;
	device->maker_string = descriptor.iManufacturer;
	device->model_string = descriptor.iProduct;
	device->speed = usb_speed_name(bus.speed);
	xSemaphoreGive(lock);
	usb_names_add(&names, address);
}

static void unlist_device(uint8_t address) {
	xSemaphoreTake(lock, portMAX_DELAY);
	devices[address - 1] = (UsbDevice){0};
	xSemaphoreGive(lock);
	usb_names_remove(&names, address);
}

static void name_received(tuh_xfer_t* transfer) {
	const bool done = transfer->result == XFER_RESULT_SUCCESS;
	usb_names_received(&names, done ? transfer->actual_len : 0,
					   !done && transfer->result != XFER_RESULT_STALLED);
}

static void read_names(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool wanted = usb_names_next(&names, devices, name_descriptor);
	xSemaphoreGive(lock);
	if (wanted) {
		usb_names_sent(
			&names, tuh_descriptor_get_string(names.address, names.string,
											  names.language, name_descriptor,
											  names.asked, name_received, 0));
	}
}

static void track_devices(void) {
	unsigned mounted = 0;
	bool busy = tuh_connected(0);
	for (unsigned index = 0; index < USB_DEVICES; index++) {
		const uint8_t address = (uint8_t)(index + 1);
		const unsigned bit = 1U << index;
		if (tuh_connected(address)) {
			if (tuh_mounted(address)) {
				mounted |= bit;
			} else {
				busy = true;
			}
		}
		if ((mounted & ~known_devices & bit) != 0) {
			list_device(address);
		} else if ((known_devices & ~mounted & bit) != 0) {
			unlist_device(address);
		}
	}
	if (busy || mounted != known_devices) {
		bus_changed_at = now_us();
	}
	known_devices = mounted;
	if (names.waiting != 0 && !names.pending &&
		now_us() - bus_changed_at >= NAMES_QUIET_US) {
		read_names();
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
	ESP_LOGI(TAG,
			 "USB host on the high-speed controller at high speed, split "
			 "transactions through hubs. High-speed PHY type %u, full-speed "
			 "PHY type %u",
			 (unsigned)USB_DWC_HS.ghwcfg2_reg.hsphytype,
			 (unsigned)USB_DWC_HS.ghwcfg2_reg.fsphytype);
	return ESP_OK;
}

static void usb_host_task(void* unused) {
	(void)unused;
	const esp_err_t result = start_host();
	atomic_store(&usb_ready, result == ESP_OK);
	startup_complete(result);
	if (result != ESP_OK) {
		vTaskDelete(NULL);
		return;
	}
	vTaskPrioritySet(NULL, PRIORITY_USB);
	for (;;) {
		(void)tuh_task_ext(POLL_MS, false);
		track_devices();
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
		if (driver_interface.address != 0) {
			registered_driver->poll(now_us());
		}
	}
}

void input_usb_start(InputSink target, void (*complete)(esp_err_t result)) {
	sink = target;
	startup_complete = complete;
	if (xTaskCreatePinnedToCore(usb_host_task, "usb host", STACK_USB_HOST, NULL,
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

static const char* presence(InputUsbDevice device, uint16_t vendor) {
	if (!device.address) {
		return "absent";
	}
	switch (vendor) {
		case 0x05AC:
			return "present (Apple)";
		case 0x1532:
			return "present (Razer)";
		default:
			return "present";
	}
}

size_t input_usb_status(char* text, size_t capacity) {
	if (!atomic_load(&usb_ready)) {
		const int length = snprintf(text, capacity, "USB: Unavailable");
		return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const char* keys = presence(keyboard_interface, keyboard_vendor);
	const char* pointer = presence(mouse_interface, mouse_vendor);
	xSemaphoreGive(lock);
	const int length =
		snprintf(text, capacity, "USB: Keyboard %s. Mouse %s.", keys, pointer);
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

bool input_usb_keyboard(void) {
	return atomic_load(&usb_ready) && keyboard_interface.address != 0;
}

bool input_usb_devices(UsbDevice list[USB_DEVICES]) {
	if (!atomic_load(&usb_ready)) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	memcpy(list, devices, sizeof(devices));
	const uint8_t keys = keyboard_interface.address;
	const uint8_t pointer = mouse_interface.address;
	unsigned used = 1U << keys | 1U << pointer | 1U << driver_interface.address;
	for (size_t slot = 0; slot < MEDIA_INTERFACES; slot++) {
		used |= 1U << media_interfaces[slot].device.address;
	}
	xSemaphoreGive(lock);
	used |= 1U << optical_address();
	for (size_t index = 0; index < USB_DEVICES; index++) {
		UsbDevice* device = &list[index];
		const size_t address = index + 1;
		device->kinds |= (address == keys ? USB_KIND_KEYBOARD : 0) |
						 (address == pointer ? USB_KIND_MOUSE : 0);
		device->used =
			(used & 1U << address) != 0 || (device->kinds & USB_KIND_HUB) != 0;
	}
	return true;
}
