#include "usb-devices.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

enum {
	DEPTH = 5,
	PLACE = 24,
	NAME = 2 * USB_DEVICES_NAME,
	KINDS = 40,
	DESCRIPTOR_CONFIGURATION = 2,
	DESCRIPTOR_STRING = 3,
	DESCRIPTOR_INTERFACE = 4,
	CONFIGURATION_BYTES = 9,
	INTERFACE_BYTES = 9,
	CLASS_HID = 3,
	CLASS_STORAGE = 8,
	CLASS_HUB = 9,
	HID_KEYBOARD = 1,
	HID_MOUSE = 2,
	POWER_UNIT_MA = 2,
	STRING_HEADER = 2,
	LANGUAGE_ENGLISH = 0x0409,
};

typedef enum { STEP_LANGUAGE, STEP_MAKER, STEP_MODEL, STEP_DONE } NameStep;

typedef struct {
	const UsbDevice* device;
	uint8_t ports[DEPTH];
	uint8_t depth;
} Place;

typedef struct {
	char place[PLACE];
	char name[NAME];
	char kinds[KINDS];
} Description;

static const char* const NOT_READY = "USB is not available.";
static const char* const NO_DEVICES = "No USB devices are connected.";

static uint8_t interface_kind(const uint8_t* descriptor) {
	switch (descriptor[5]) {
		case CLASS_HUB:
			return USB_KIND_HUB;
		case CLASS_STORAGE:
			return USB_KIND_STORAGE;
		case CLASS_HID:
			return descriptor[7] == HID_KEYBOARD ? USB_KIND_KEYBOARD
				   : descriptor[7] == HID_MOUSE  ? USB_KIND_MOUSE
												 : 0;
		default:
			return 0;
	}
}

void usb_device_configuration(UsbDevice* device, const uint8_t* descriptor,
							  size_t length) {
	if (length < CONFIGURATION_BYTES ||
		descriptor[1] != DESCRIPTOR_CONFIGURATION) {
		return;
	}
	device->milliamps = (uint16_t)(descriptor[8] * POWER_UNIT_MA);
	for (size_t at = 0; at + 1 < length && descriptor[at] >= 2 &&
						descriptor[at] <= length - at;
		 at += descriptor[at]) {
		if (descriptor[at + 1] == DESCRIPTOR_INTERFACE &&
			descriptor[at] >= INTERFACE_BYTES) {
			device->kinds |= interface_kind(descriptor + at);
		}
	}
}

void usb_device_text(char text[USB_DEVICES_NAME], const uint8_t* descriptor,
					 size_t length) {
	size_t used = 0;
	const bool valid = length >= 2 && descriptor[1] == DESCRIPTOR_STRING;
	const size_t end = !valid                   ? 0
					   : descriptor[0] < length ? descriptor[0]
												: length;
	for (size_t at = 2; at + 1 < end && used < USB_DEVICES_NAME - 1; at += 2) {
		const char letter = (char)descriptor[at];
		const bool safe = descriptor[at + 1] == 0 && letter >= ' ' &&
						  letter <= '~' && strchr("\"\\<>&", letter) == NULL;
		const bool gap = letter == ' ' && (used == 0 || text[used - 1] == ' ');
		if (safe && !gap) {
			text[used++] = letter;
		}
	}
	while (used > 0 && text[used - 1] == ' ') {
		used--;
	}
	text[used] = '\0';
}

void usb_names_add(UsbNames* names, uint8_t address) {
	names->waiting |= 1U << (address - 1);
}

void usb_names_remove(UsbNames* names, uint8_t address) {
	names->waiting &= ~(1U << (address - 1));
	if (names->address == address) {
		names->address = 0;
	}
}

static void finish_names(UsbNames* names) {
	usb_names_remove(names, names->address);
}

static void store_string(UsbNames* names, UsbDevice* device,
						 const uint8_t* descriptor) {
	if (names->step == STEP_LANGUAGE && names->received >= 4) {
		names->language = (uint16_t)(descriptor[2] | descriptor[3] << 8);
	} else if (names->step == STEP_MAKER) {
		usb_device_text(device->maker, descriptor, names->received);
	} else if (names->step == STEP_MODEL) {
		usb_device_text(device->model, descriptor, names->received);
	}
}

static void start_names(UsbNames* names) {
	uint8_t address = 1;
	while ((names->waiting & 1U << (address - 1)) == 0) {
		address++;
	}
	names->address = address;
	names->step = STEP_LANGUAGE;
	names->string = 0;
	names->language = 0;
	names->asked = STRING_HEADER;
	names->broken = false;
}

bool usb_names_next(UsbNames* names, UsbDevice list[USB_DEVICES],
					const uint8_t descriptor[USB_NAMES_BUFFER]) {
	if (names->pending || names->waiting == 0) {
		return false;
	}
	if (names->address == 0) {
		start_names(names);
		const UsbDevice* device = &list[names->address - 1];
		if (device->maker_string == 0 && device->model_string == 0) {
			finish_names(names);
			return false;
		}
		return true;
	}
	if (names->broken) {
		finish_names(names);
		return false;
	}
	if (names->asked == STRING_HEADER && names->received == STRING_HEADER &&
		descriptor[0] > STRING_HEADER) {
		names->asked =
			descriptor[0] < USB_NAMES_BUFFER ? descriptor[0] : USB_NAMES_BUFFER;
		return true;
	}
	UsbDevice* device = &list[names->address - 1];
	if (names->asked > STRING_HEADER) {
		store_string(names, device, descriptor);
	}
	if (names->step == STEP_LANGUAGE && names->language == 0) {
		names->language = LANGUAGE_ENGLISH;
	}
	names->asked = STRING_HEADER;
	names->string = 0;
	while (names->string == 0 && ++names->step < STEP_DONE) {
		names->string = names->step == STEP_MAKER ? device->maker_string
												  : device->model_string;
	}
	if (names->step == STEP_DONE) {
		finish_names(names);
		return false;
	}
	return true;
}

void usb_names_sent(UsbNames* names, bool sent) {
	names->pending = sent;
	if (!sent) {
		finish_names(names);
	}
}

void usb_names_received(UsbNames* names, size_t length, bool broken) {
	names->pending = false;
	names->received =
		(uint8_t)(length < USB_NAMES_BUFFER ? length : USB_NAMES_BUFFER);
	names->broken = broken;
}

static bool find_place(const UsbDevice list[USB_DEVICES],
					   const UsbDevice* device, Place* place) {
	*place = (Place){.device = device};
	if (device->speed == NULL) {
		return false;
	}
	while (device->hub != 0) {
		if (place->depth == DEPTH || device->hub > USB_DEVICES) {
			return false;
		}
		memmove(place->ports + 1, place->ports, DEPTH - 1);
		place->ports[0] = device->port;
		place->depth++;
		device = &list[device->hub - 1];
		if (device->speed == NULL) {
			return false;
		}
	}
	return true;
}

static size_t sort_places(const UsbDevice list[USB_DEVICES],
						  Place places[USB_DEVICES]) {
	size_t count = 0;
	for (size_t index = 0; index < USB_DEVICES; index++) {
		Place place;
		if (!find_place(list, &list[index], &place)) {
			continue;
		}
		size_t at = count++;
		for (; at > 0 && memcmp(places[at - 1].ports, place.ports, DEPTH) > 0;
			 at--) {
			places[at] = places[at - 1];
		}
		places[at] = place;
	}
	return count;
}

static size_t added(size_t capacity, size_t used, int length) {
	return length < 0 || (size_t)length >= capacity - used
			   ? capacity
			   : used + (size_t)length;
}

#define ADD(text, capacity, used, ...) \
	added(capacity, used,              \
		  snprintf((text) + (used), (capacity) - (used), __VA_ARGS__))

static void describe_place(const Place* place, char text[PLACE]) {
	size_t used = ADD(text, PLACE, 0, "%s", place->depth == 0 ? "Board" : "");
	for (size_t index = 0; index < place->depth; index++) {
		used = ADD(text, PLACE, used, "%s%u", index > 0 ? "." : "",
				   place->ports[index]);
	}
}

static void describe_name(const UsbDevice* device, char text[NAME]) {
	const size_t maker = strlen(device->maker);
	const bool repeated = strncmp(device->maker, device->model, maker) == 0;
	(void)snprintf(text, NAME, "%s%s%s", repeated ? "" : device->maker,
				   repeated || device->model[0] == '\0' ? "" : " ",
				   device->model);
	if (text[0] == '\0') {
		(void)snprintf(text, NAME, "No name");
	}
}

const char* usb_speed_name(unsigned speed) {
	static const char* const names[] = {"full", "low", "high"};
	return speed < sizeof(names) / sizeof(names[0]) ? names[speed] : "unknown";
}

static void describe_kinds(const UsbDevice* device, char text[KINDS]) {
	static const char* const names[] = {"hub", "keyboard", "mouse", "storage"};
	size_t used = 0;
	for (size_t index = 0; index < sizeof(names) / sizeof(names[0]); index++) {
		if ((device->kinds & (1U << index)) != 0) {
			used = ADD(text, KINDS, used, "%s%s", used > 0 ? ", " : "",
					   names[index]);
		}
	}
	if (used == 0) {
		(void)ADD(text, KINDS, 0, "other");
	}
}

static void describe(const Place* place, Description* description) {
	describe_place(place, description->place);
	describe_name(place->device, description->name);
	describe_kinds(place->device, description->kinds);
}

size_t usb_devices_json(const UsbDevice list[USB_DEVICES], bool ready,
						char* json, size_t capacity) {
	Place places[USB_DEVICES];
	const size_t count = ready ? sort_places(list, places) : 0;
	size_t used = ADD(json, capacity, 0, "{\"title\":\"USB devices\",");
	if (count == 0) {
		used = ADD(json, capacity, used,
				   "\"cols\":[\"Device\"],\"rows\":[[\"%s\"]]}",
				   ready ? NO_DEVICES : NOT_READY);
		return used < capacity ? used : 0;
	}
	used = ADD(json, capacity, used,
			   "\"cols\":[\"Port\",\"Device\",\"ID\",\"Type\",\"Speed\","
			   "\"Max mA:n\",\"In use\"],\"rows\":[");
	for (size_t index = 0; index < count; index++) {
		const UsbDevice* device = places[index].device;
		Description text;
		describe(&places[index], &text);
		text.kinds[0] = (char)toupper((unsigned char)text.kinds[0]);
		used = ADD(json, capacity, used,
				   "%s[\"%s\",\"%s\",\"%04x:%04x\",\"%s\",\"%c%s\",%u,\"%s\"]",
				   index > 0 ? "," : "", text.place, text.name, device->vendor,
				   device->product, text.kinds,
				   toupper((unsigned char)device->speed[0]), device->speed + 1,
				   device->milliamps, device->used ? "Yes" : "No");
	}
	used = ADD(json, capacity, used, "]}");
	return used < capacity ? used : 0;
}

void usb_devices_print(const UsbDevice list[USB_DEVICES], bool ready,
					   void (*print)(const char* line)) {
	Place places[USB_DEVICES];
	const size_t count = ready ? sort_places(list, places) : 0;
	print(!ready ? NOT_READY : count == 0 ? NO_DEVICES : "USB devices:");
	for (size_t index = 0; index < count; index++) {
		const UsbDevice* device = places[index].device;
		char line[USB_DEVICES_LINE];
		Description text;
		describe(&places[index], &text);
		(void)snprintf(line, sizeof(line),
					   "%*s%s%s: %s, %04x:%04x, %s, %s speed, max %u mA, %s",
					   2 * (places[index].depth + 1), "",
					   places[index].depth == 0 ? "" : "Port ", text.place,
					   text.name, device->vendor, device->product, text.kinds,
					   device->speed, device->milliamps,
					   device->used ? "in use" : "not in use");
		print(line);
	}
}
