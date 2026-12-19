#include "usb-devices.h"

#include <stdio.h>
#include <string.h>

enum { HUB_ONBOARD = 13, HUB_DESK = 14, HUB_INNER = 15, OUTPUT = 4096 };

static int failures;
static char output[OUTPUT];
static UsbDevice list[USB_DEVICES];

static void check(const char* claim, bool holds) {
	printf("%s usb devices: %s\n", holds ? "ok  " : "FAIL", claim);
	failures += !holds;
}

static void print(const char* line) {
	const size_t used = strlen(output);
	(void)snprintf(output + used, sizeof(output) - used, "%s\n", line);
}

static bool prints(bool ready, const char* wanted) {
	output[0] = '\0';
	usb_devices_print(list, ready, print);
	if (strcmp(output, wanted) == 0) {
		return true;
	}
	printf("  wanted:\n%s  got:\n%s", wanted, output);
	return false;
}

static bool sends(const char* wanted) {
	output[0] = '\0';
	(void)usb_devices_json(list, true, output, sizeof(output));
	if (strstr(output, wanted) != NULL) {
		return true;
	}
	printf("  wanted: %s\n  got: %s\n", wanted, output);
	return false;
}

static void name(char text[USB_DEVICES_NAME], const char* letters) {
	uint8_t descriptor[2 + 2 * 126] = {0, 3};
	const size_t count = strlen(letters);
	for (size_t index = 0; index < count; index++) {
		descriptor[2 + 2 * index] = (uint8_t)letters[index];
	}
	descriptor[0] = (uint8_t)(2 + 2 * count);
	usb_device_text(text, descriptor, descriptor[0]);
}

static UsbDevice* plug(unsigned address, uint8_t hub, uint8_t port,
					   const char* maker, const char* model) {
	UsbDevice* device = &list[address - 1];
	*device = (UsbDevice){.speed = "full",
						  .vendor = 0x1234,
						  .product = (uint16_t)address,
						  .milliamps = 100,
						  .hub = hub,
						  .port = port};
	name(device->maker, maker);
	name(device->model, model);
	return device;
}

static void plug_hub(unsigned address, uint8_t hub, uint8_t port,
					 const char* model) {
	UsbDevice* device = plug(address, hub, port, "", model);
	device->speed = "high";
	device->kinds = USB_KIND_HUB;
	device->used = true;
}

static void desk(void) {
	memset(list, 0, sizeof(list));
	plug_hub(HUB_ONBOARD, 0, 0, "USB2.0 Hub");
	UsbDevice* mouse = plug(1, HUB_ONBOARD, 3, "Razer", "Razer Basilisk V3");
	mouse->kinds = USB_KIND_KEYBOARD | USB_KIND_MOUSE;
	mouse->used = true;
	UsbDevice* keyboard = plug(2, HUB_ONBOARD, 1, "Acme", "Keyboard");
	keyboard->kinds = USB_KIND_KEYBOARD;
	keyboard->used = true;
	keyboard->speed = "low";
}

static void nest(void) {
	desk();
	plug_hub(HUB_INNER, HUB_DESK, 4, "Inner Hub");
	plug_hub(HUB_DESK, HUB_ONBOARD, 2, "Desk Hub");
	UsbDevice* stick = plug(3, HUB_INNER, 1, "Acme", "Stick");
	stick->kinds = USB_KIND_STORAGE;
	stick->speed = "high";
	stick->milliamps = 500;
	(void)plug(4, HUB_DESK, 10, "", "");
}

static const char* const DESK =
	"USB devices:\n"
	"  Board: USB2.0 Hub, 1234:000d, hub, high speed, max 100 mA, in use\n"
	"    Port 1: Acme Keyboard, 1234:0002, keyboard, low speed, max 100 mA, "
	"in use\n"
	"    Port 3: Razer Basilisk V3, 1234:0001, keyboard, mouse, full speed, "
	"max 100 mA, in use\n";

static void trees(void) {
	memset(list, 0, sizeof(list));
	check("no device gives one sentence",
		  prints(true, "No USB devices are connected.\n") &&
			  sends("\"rows\":[[\"No USB devices are connected.\"]]"));
	check("a failed USB host gives one sentence",
		  prints(false, "USB is not available.\n"));
	desk();
	check("keyboard and mouse stand below the onboard hub by port",
		  prints(true, DESK) &&
			  sends("\"rows\":[[\"Board\",\"USB2.0 Hub\",\"1234:000d\","
					"\"hub\",\"high\",100,\"yes\"],[\"1\",\"Acme Keyboard\"") &&
			  sends("[\"3\",\"Razer Basilisk V3\",\"1234:0001\","
					"\"keyboard, mouse\",\"full\",100,\"yes\"]]}"));
	nest();
	check("nested hubs show each port on the way",
		  prints(
			  true,
			  "USB devices:\n"
			  "  Board: USB2.0 Hub, 1234:000d, hub, high speed, max 100 mA, "
			  "in use\n"
			  "    Port 1: Acme Keyboard, 1234:0002, keyboard, low speed, "
			  "max 100 mA, in use\n"
			  "    Port 2: Desk Hub, 1234:000e, hub, high speed, max 100 mA, "
			  "in use\n"
			  "      Port 2.4: Inner Hub, 1234:000f, hub, high speed, "
			  "max 100 mA, in use\n"
			  "        Port 2.4.1: Acme Stick, 1234:0003, storage, high speed, "
			  "max 500 mA, not in use\n"
			  "      Port 2.10: No name, 1234:0004, other, full speed, "
			  "max 100 mA, not in use\n"
			  "    Port 3: Razer Basilisk V3, 1234:0001, keyboard, mouse, "
			  "full speed, max 100 mA, in use\n"));
	list[HUB_DESK - 1] = (UsbDevice){0};
	check("an unplugged hub takes the devices behind it along",
		  prints(true, DESK));
	list[HUB_ONBOARD - 1].hub = HUB_ONBOARD;
	check("a hub that claims to be its own parent ends the search",
		  prints(true, "No USB devices are connected.\n"));
}

static bool safe(const char* text) {
	for (; *text != '\0'; text++) {
		if (*text < ' ' || *text > '~' || strchr("\"\\<>&", *text) != NULL) {
			return false;
		}
	}
	return true;
}

static void strings(void) {
	char text[USB_DEVICES_NAME];
	name(text, "\x1b[2J<b onclick=\"x\">\\ & \r\n\x07  Evil\x7f \xff ");
	check("control, quote and markup characters are dropped",
		  safe(text) && strcmp(text, "[2Jb onclick=x Evil") == 0);
	const uint8_t wide[] = {8, 3, 'A', 0x30, 'B', 0, 'C', 0xD8};
	usb_device_text(text, wide, sizeof(wide));
	check("other scripts are dropped", strcmp(text, "B") == 0);
	const uint8_t cut[] = {60, 3, 'A', 0, 'B', 0, 'C'};
	usb_device_text(text, cut, sizeof(cut));
	check("a string shorter than it claims ends where the data ends",
		  strcmp(text, "AB") == 0);
	usb_device_text(text, cut, 1);
	check("a string without a header is empty", text[0] == '\0');
	char letters[121];
	memset(letters, 'W', sizeof(letters) - 1);
	letters[sizeof(letters) - 1] = '\0';
	name(text, letters);
	check("a long string is cut", strlen(text) == USB_DEVICES_NAME - 1);
}

static void configurations(void) {
	const uint8_t combined[] = {
		9, 2, 43, 0, 3, 1, 0, 0xA0, 250, 9, 4, 0,  0, 1,    3,
		1, 1, 0,  7, 5, 0, 0, 0,    0,   0, 9, 4,  1, 0,    0,
		3, 1, 2,  0, 9, 4, 2, 0,    0,   8, 6, 80, 0, 0xFF,
	};
	UsbDevice device = {0};
	usb_device_configuration(&device, combined, 43);
	check("interface classes give the types and the current is in mA",
		  device.kinds ==
				  (USB_KIND_KEYBOARD | USB_KIND_MOUSE | USB_KIND_STORAGE) &&
			  device.milliamps == 500);
	device = (UsbDevice){0};
	usb_device_configuration(&device, combined, 33);
	check("a cut interface is left out", device.kinds == USB_KIND_KEYBOARD);
	const uint8_t endless[] = {9, 2, 12, 0, 1, 1, 0, 0x80, 50, 0, 4, 0};
	device = (UsbDevice){0};
	usb_device_configuration(&device, endless, sizeof(endless));
	check("a descriptor of length 0 ends the search", device.kinds == 0);
}

typedef struct {
	const char* letters;
	unsigned sent;
	unsigned answered;
	uint8_t stalled;
	unsigned broken_at;
	unsigned removed_at;
} Bus;

static uint8_t reply[USB_NAMES_BUFFER];

static void answer(const UsbNames* names, const Bus* bus, size_t* length) {
	uint8_t whole[USB_NAMES_BUFFER] = {4, 3, 7, 4};
	if (names->string != 0) {
		const size_t count = strlen(bus->letters);
		whole[0] = (uint8_t)(4 + 2 * count);
		whole[2] = (uint8_t)('0' + names->string);
		whole[3] = 0;
		for (size_t index = 0; index < count; index++) {
			whole[4 + 2 * index] = (uint8_t)bus->letters[index];
			whole[5 + 2 * index] = 0;
		}
	}
	*length = names->asked < whole[0] ? names->asked : whole[0];
	memcpy(reply, whole, *length);
}

static void read_names(UsbNames* names, Bus* bus) {
	for (int turn = 0; turn < 100; turn++) {
		if (!usb_names_next(names, list, reply)) {
			continue;
		}
		bus->sent++;
		usb_names_sent(names, true);
		if (usb_names_next(names, list, reply)) {
			check("one transfer at a time", false);
		}
		size_t length = 0;
		const bool removed = bus->sent == bus->removed_at;
		const bool broken = removed || bus->sent == bus->broken_at;
		if (!broken && (names->string == 0 || names->string != bus->stalled)) {
			answer(names, bus, &length);
			bus->answered++;
		}
		usb_names_received(names, length, broken);
		if (removed) {
			const uint8_t address = names->address;
			list[address - 1] = (UsbDevice){0};
			usb_names_remove(names, address);
		}
	}
}

static void two_devices(UsbNames* names) {
	desk();
	memset(list[0].maker, 0, 2 * USB_DEVICES_NAME);
	memset(list[1].maker, 0, 2 * USB_DEVICES_NAME);
	*names = (UsbNames){0};
	for (uint8_t address = 1; address <= 2; address++) {
		list[address - 1].maker_string = (uint8_t)(2 * address - 1);
		list[address - 1].model_string = (uint8_t)(2 * address);
		usb_names_add(names, address);
	}
}

static bool named(unsigned address, const char* maker, const char* model) {
	const UsbDevice* device = &list[address - 1];
	return strcmp(device->maker, maker) == 0 &&
		   strcmp(device->model, model) == 0;
}

static void reading(void) {
	UsbNames names;
	two_devices(&names);
	Bus bus = {.letters = " Acme"};
	read_names(&names, &bus);
	check("the names of two devices are read one after the other",
		  bus.sent == 12 && named(1, "1 Acme", "2 Acme") &&
			  named(2, "3 Acme", "4 Acme") && names.waiting == 0);
	two_devices(&names);
	bus = (Bus){.letters = "x", .stalled = 1};
	read_names(&names, &bus);
	check("a refused string leaves the other names readable",
		  named(1, "", "2x") && named(2, "3x", "4x"));
	two_devices(&names);
	bus = (Bus){.letters = "x", .broken_at = 3};
	read_names(&names, &bus);
	check("a device that stops answering is asked no more",
		  bus.sent == 9 && named(1, "", "") && named(2, "3x", "4x"));
	bool survived = true;
	for (unsigned at = 1; at <= 12; at++) {
		two_devices(&names);
		bus = (Bus){.letters = "x", .removed_at = at};
		read_names(&names, &bus);
		survived &= names.waiting == 0 && names.address == 0 &&
					(at <= 6 ? named(2, "3x", "4x") && list[0].speed == NULL
							 : named(1, "1x", "2x") && list[1].speed == NULL);
	}
	check("a device unplugged at any transfer leaves the other named",
		  survived);
	two_devices(&names);
	list[0].maker_string = 0;
	list[0].model_string = 0;
	list[1].maker_string = 0;
	bus = (Bus){.letters = "x"};
	read_names(&names, &bus);
	check("strings a device does not have are not asked for",
		  bus.sent == 4 && named(1, "", "") && named(2, "", "4x"));
}

static void full_table(void) {
	char letters[USB_DEVICES_NAME];
	memset(letters, 'M', sizeof(letters) - 1);
	letters[sizeof(letters) - 1] = '\0';
	for (unsigned address = 1; address <= USB_DEVICES; address++) {
		plug_hub(address, address == 1 ? 0 : 1, (uint8_t)(255 - address),
				 letters);
		memset(list[address - 1].maker, 'V', USB_DEVICES_NAME - 1);
		list[address - 1].kinds = 15;
		list[address - 1].milliamps = 510;
	}
	const size_t used = usb_devices_json(list, true, output, sizeof(output));
	printf("     a full table takes %zu bytes\n", used);
	check("a full table with the longest names fits 4096 bytes",
		  used != 0 && used == strlen(output) && output[used - 1] == '}');
	check("a table that does not fit gives nothing",
		  usb_devices_json(list, true, output, used) == 0);
}

int main(void) {
	trees();
	strings();
	configurations();
	reading();
	full_table();
	return failures != 0;
}
