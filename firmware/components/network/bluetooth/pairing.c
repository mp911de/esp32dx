#include "pairing.h"

#include <stdio.h>
#include <string.h>

enum {
	MAJOR_PERIPHERAL = 5,
	MINOR_KEYBOARD = 0x10,
	MINOR_POINTING = 0x20,
};

static const char* const STATE_NAMES[PAIRING_STATES] = {
	[PAIRING_ABSENT] = "absent",       [PAIRING_STARTING] = "starting",
	[PAIRING_LOST] = "lost",           [PAIRING_IDLE] = "idle",
	[PAIRING_SCANNING] = "scanning",   [PAIRING_PAIRING] = "pairing",
	[PAIRING_PAIRED] = "paired",       [PAIRING_SILENT] = "silent",
	[PAIRING_REFUSED] = "refused",     [PAIRING_WRONG_CODE] = "wrong_code",
	[PAIRING_TIMEOUT] = "timeout",     [PAIRING_GONE] = "gone",
	[PAIRING_DIFFERENT] = "different", [PAIRING_FULL] = "full"};

static const char* const KIND_NAMES[] = {"keyboard", "mouse", "other"};

static bool can_start_scan(PairingState state) {
	return state == PAIRING_IDLE || state >= PAIRING_PAIRED;
}

static bool addresses_equal(const uint8_t a[PAIRING_ADDRESS],
							const uint8_t b[PAIRING_ADDRESS]) {
	return memcmp(a, b, PAIRING_ADDRESS) == 0;
}

static size_t device_index(const PairingDevice* devices, size_t count,
						   const uint8_t address[PAIRING_ADDRESS]) {
	for (size_t index = 0; index < count; index++) {
		if (addresses_equal(devices[index].address, address)) {
			return index;
		}
	}
	return count;
}

static PairingDevice* find_device(PairingDevice* devices, size_t count,
								  const uint8_t address[PAIRING_ADDRESS]) {
	const size_t index = device_index(devices, count, address);
	return index < count ? &devices[index] : NULL;
}

static void remove_device(PairingDevice* devices, size_t* count,
						  const PairingDevice* device) {
	const size_t index = (size_t)(device - devices);
	memmove(&devices[index], &devices[index + 1],
			(*count - index - 1) * sizeof(PairingDevice));
	(*count)--;
}

bool pairing_targets(const Pairing* pairing,
					 const uint8_t address[PAIRING_ADDRESS]) {
	return pairing->state == PAIRING_PAIRING &&
		   addresses_equal(pairing->target.address, address);
}

static void store_paired_device(Pairing* pairing, const PairingDevice* device) {
	PairingDevice* slot =
		find_device(pairing->paired, pairing->paired_count, device->address);
	if (slot == NULL && pairing->paired_count < PAIRING_PAIRED_LIMIT) {
		slot = &pairing->paired[pairing->paired_count++];
	}
	if (slot != NULL) {
		*slot = *device;
	}
}

void pairing_started(Pairing* pairing, bool answers) {
	if (pairing->state == PAIRING_STARTING) {
		pairing->state = answers ? PAIRING_IDLE : PAIRING_SILENT;
	}
}

bool pairing_scan(Pairing* pairing, uint64_t now_ms) {
	if (!can_start_scan(pairing->state)) {
		return false;
	}
	pairing->state = PAIRING_SCANNING;
	pairing->found_count = 0;
	pairing->deadline_ms = now_ms + PAIRING_SCAN_MS;
	return true;
}

void pairing_found(Pairing* pairing, const PairingDevice* device) {
	if (pairing->state != PAIRING_SCANNING ||
		find_device(pairing->paired, pairing->paired_count, device->address) !=
			NULL) {
		return;
	}
	PairingDevice* slot =
		find_device(pairing->found, pairing->found_count, device->address);
	if (slot == NULL) {
		if (pairing->found_count == PAIRING_FOUND_LIMIT) {
			return;
		}
		slot = &pairing->found[pairing->found_count++];
		*slot = *device;
		slot->connected = false;
		slot->unreadable = false;
		slot->name[0] = '\0';
	}
	slot->signal = device->signal;
	if (device->name[0] != '\0') {
		(void)pairing_sanitize_name(
			slot->name, device->name,
			strnlen(device->name, sizeof(device->name)));
	}
	if (slot->name[0] == '\0') {
		pairing_address_text(slot->address, slot->name);
	}
}

void pairing_scan_done(Pairing* pairing) {
	if (pairing->state == PAIRING_SCANNING) {
		pairing->state = PAIRING_IDLE;
	}
}

bool pairing_begin(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
				   uint64_t now_ms) {
	const PairingDevice* device =
		find_device(pairing->found, pairing->found_count, address);
	if (device == NULL || !(can_start_scan(pairing->state) ||
							pairing->state == PAIRING_SCANNING)) {
		return false;
	}
	pairing->target = *device;
	if (pairing->paired_count == PAIRING_PAIRED_LIMIT) {
		pairing->state = PAIRING_FULL;
		return false;
	}
	pairing->prompt = PAIRING_PROMPT_NONE;
	pairing->code[0] = '\0';
	pairing->deadline_ms = now_ms + PAIRING_TIMEOUT_MS;
	pairing->state = PAIRING_PAIRING;
	return true;
}

void pairing_prompt(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					PairingPrompt prompt, const char* code) {
	if (pairing_targets(pairing, address)) {
		pairing->prompt = prompt;
		(void)snprintf(pairing->code, sizeof(pairing->code), "%s", code);
	}
}

void pairing_finished(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					  PairingState outcome) {
	if (!pairing_targets(pairing, address) || outcome < PAIRING_PAIRED ||
		outcome == PAIRING_SILENT || outcome > PAIRING_GONE) {
		return;
	}
	pairing->code[0] = '\0';
	pairing->state =
		outcome == PAIRING_WRONG_CODE && pairing->prompt == PAIRING_PROMPT_NONE
			? PAIRING_REFUSED
			: outcome;
	if (outcome != PAIRING_PAIRED) {
		return;
	}
	pairing->target.connected = true;
	pairing->target.signal = 0;
	store_paired_device(pairing, &pairing->target);
	const PairingDevice* found =
		find_device(pairing->found, pairing->found_count, address);
	if (found != NULL) {
		remove_device(pairing->found, &pairing->found_count, found);
	}
}

void pairing_connected(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					   bool connected) {
	PairingDevice* device =
		find_device(pairing->paired, pairing->paired_count, address);
	if (device != NULL) {
		device->connected = connected;
	}
	if (!connected && pairing_targets(pairing, address)) {
		pairing->code[0] = '\0';
		pairing->state = PAIRING_GONE;
	}
}

bool pairing_forget(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS]) {
	const PairingDevice* device =
		find_device(pairing->paired, pairing->paired_count, address);
	if (device == NULL || pairing->state == PAIRING_ABSENT ||
		pairing->state == PAIRING_STARTING) {
		return false;
	}
	remove_device(pairing->paired, &pairing->paired_count, device);
	return true;
}

bool pairing_confirm(Pairing* pairing, const uint8_t address[PAIRING_ADDRESS],
					 bool same) {
	if (!pairing_targets(pairing, address) ||
		pairing->prompt != PAIRING_PROMPT_COMPARE) {
		return false;
	}
	pairing->prompt = PAIRING_PROMPT_NONE;
	pairing->code[0] = '\0';
	if (!same) {
		pairing->state = PAIRING_DIFFERENT;
	}
	return true;
}

bool pairing_accepts(const Pairing* pairing,
					 const uint8_t address[PAIRING_ADDRESS]) {
	return pairing_targets(pairing, address) ||
		   pairing_find_paired_device(pairing, address) != NULL;
}

void pairing_unreadable(Pairing* pairing,
						const uint8_t address[PAIRING_ADDRESS]) {
	PairingDevice* device =
		find_device(pairing->paired, pairing->paired_count, address);
	if (device != NULL) {
		device->unreadable = true;
	}
}

bool pairing_expire_if_due(Pairing* pairing, uint64_t now_ms) {
	if ((pairing->state != PAIRING_PAIRING &&
		 pairing->state != PAIRING_SCANNING) ||
		now_ms < pairing->deadline_ms) {
		return false;
	}
	pairing->code[0] = '\0';
	pairing->prompt = PAIRING_PROMPT_NONE;
	pairing->state =
		pairing->state == PAIRING_PAIRING ? PAIRING_TIMEOUT : PAIRING_IDLE;
	return true;
}

void pairing_lost(Pairing* pairing) {
	if (pairing->state != PAIRING_ABSENT) {
		pairing->code[0] = '\0';
		pairing->prompt = PAIRING_PROMPT_NONE;
		pairing->state = PAIRING_LOST;
	}
	for (size_t index = 0; index < pairing->paired_count; index++) {
		pairing->paired[index].connected = false;
	}
}

void pairing_silent(Pairing* pairing) {
	if (pairing->state != PAIRING_ABSENT &&
		pairing->state != PAIRING_STARTING && pairing->state != PAIRING_LOST) {
		pairing->code[0] = '\0';
		pairing->state = PAIRING_SILENT;
	}
	for (size_t index = 0; index < pairing->paired_count; index++) {
		pairing->paired[index].connected = false;
	}
}

void pairing_radio_recovered(Pairing* pairing) {
	if (pairing->state == PAIRING_SILENT) {
		pairing->state = PAIRING_IDLE;
	}
}

const PairingDevice* pairing_find_paired_device(
	const Pairing* pairing, const uint8_t address[PAIRING_ADDRESS]) {
	const size_t index =
		device_index(pairing->paired, pairing->paired_count, address);
	return index < pairing->paired_count ? &pairing->paired[index] : NULL;
}

size_t pairing_format_status(const Pairing* pairing, char* text,
							 size_t capacity) {
	const char* name = pairing->target.name;
	const char* code =
		pairing->prompt == PAIRING_PROMPT_PIN ? "PIN" : "passkey";
	const bool compare = pairing->prompt == PAIRING_PROMPT_COMPARE;
	int length = 0;
	switch (pairing->state) {
		case PAIRING_ABSENT:
#ifdef BLUETOOTH_UNSUPPORTED
			length = snprintf(text, capacity, "Bluetooth not supported.");
#else
			length = snprintf(text, capacity, "No radio module.");
#endif
			break;
		case PAIRING_STARTING:
			length = snprintf(text, capacity, "The Radio module is starting.");
			break;
		case PAIRING_IDLE:
			length = snprintf(text, capacity,
							  "Search to find keyboards and mice nearby.");
			break;
		case PAIRING_SCANNING:
			length =
				snprintf(text, capacity,
						 "Searching. Put your keyboard or mouse in pairing "
						 "mode.");
			break;
		case PAIRING_PAIRING:
			if (pairing->prompt == PAIRING_PROMPT_NONE) {
				length = snprintf(text, capacity, "Pairing with %s.", name);
			} else if (compare) {
				length =
					snprintf(text, capacity,
							 "Choose Same if %s shows this number too.", name);
			} else {
				length = snprintf(text, capacity,
								  "Type this %s on %s, then press Enter.", code,
								  name);
			}
			break;
		case PAIRING_PAIRED:
			length = snprintf(text, capacity, "%s is paired.", name);
			break;
		case PAIRING_LOST:
			length = snprintf(text, capacity,
							  "The Radio module stopped working. Restart the "
							  "Device to use Bluetooth again. USB keyboards "
							  "and mice keep working.");
			break;
		case PAIRING_SILENT:
			length =
				snprintf(text, capacity, "The Radio module does not answer.");
			break;
		case PAIRING_REFUSED:
			length = snprintf(text, capacity, "%s refused to pair.", name);
			break;
		case PAIRING_WRONG_CODE:
			length = snprintf(text, capacity,
							  "%s did not accept the %s. Pair again for a new "
							  "one.",
							  name, code);
			break;
		case PAIRING_TIMEOUT:
			length = snprintf(text, capacity,
							  "%s did not answer. Put it in pairing mode and "
							  "pair again.",
							  name);
			break;
		case PAIRING_GONE:
			length =
				snprintf(text, capacity,
						 "%s went away. Bring it closer and pair again.", name);
			break;
		case PAIRING_DIFFERENT:
			length = snprintf(text, capacity,
							  "%s showed a different number, so it is not "
							  "paired.",
							  name);
			break;
		case PAIRING_FULL:
			length = snprintf(text, capacity,
							  "The Device keeps %d paired devices. Forget one "
							  "to pair %s.",
							  PAIRING_PAIRED_LIMIT, name);
			break;
		default:
			break;
	}
	return length > 0 && (size_t)length < capacity ? (size_t)length : 0;
}

static size_t utf8_sequence_length(const unsigned char* text, size_t length) {
	const unsigned lead = text[0];
	if (lead >= 0x20U && lead < 0x7FU) {
		return 1;
	}
	size_t size = 0;
	unsigned low = 0x80U;
	unsigned high = 0xBFU;
	if (lead >= 0xC2U && lead <= 0xDFU) {
		size = 2;
	} else if (lead >= 0xE0U && lead <= 0xEFU) {
		size = 3;
		low = lead == 0xE0U ? 0xA0U : low;
		high = lead == 0xEDU ? 0x9FU : high;
	} else if (lead >= 0xF0U && lead <= 0xF4U) {
		size = 4;
		low = lead == 0xF0U ? 0x90U : low;
		high = lead == 0xF4U ? 0x8FU : high;
	}
	if (size == 0 || size > length || text[1] < low || text[1] > high) {
		return 0;
	}
	for (size_t index = 2; index < size; index++) {
		if (text[index] < 0x80U || text[index] > 0xBFU) {
			return 0;
		}
	}
	return size;
}

size_t pairing_sanitize_name(char name[PAIRING_NAME], const char* text,
							 size_t length) {
	const unsigned char* bytes = (const unsigned char*)text;
	size_t used = 0;
	size_t index = 0;
	while (index < length && bytes[index] != 0) {
		const size_t size = utf8_sequence_length(bytes + index, length - index);
		if (size == 0) {
			index++;
			continue;
		}
		if (used + size > PAIRING_NAME - 1) {
			break;
		}
		memcpy(name + used, bytes + index, size);
		used += size;
		index += size;
	}
	name[used] = '\0';
	return used;
}

const char* pairing_state_name(PairingState state) {
	return state < PAIRING_STATES ? STATE_NAMES[state] : "absent";
}

const char* pairing_kind_name(PairingKind kind) {
	return kind <= PAIRING_OTHER ? KIND_NAMES[kind] : "other";
}

PairingKind pairing_kind_of_class(uint32_t class_of_device) {
	const uint32_t major = (class_of_device >> 8) & 0x1FU;
	const uint32_t minor = (class_of_device >> 2) & 0x3FU;
	if (major != MAJOR_PERIPHERAL) {
		return PAIRING_OTHER;
	}
	if ((minor & MINOR_KEYBOARD) != 0) {
		return PAIRING_KEYBOARD;
	}
	return (minor & MINOR_POINTING) != 0 ? PAIRING_MOUSE : PAIRING_OTHER;
}

void pairing_address_text(const uint8_t address[PAIRING_ADDRESS],
						  char text[PAIRING_ADDRESS_TEXT]) {
	(void)snprintf(text, PAIRING_ADDRESS_TEXT, "%02X:%02X:%02X:%02X:%02X:%02X",
				   address[0], address[1], address[2], address[3], address[4],
				   address[5]);
}

static int hex_digit(char digit) {
	if (digit >= '0' && digit <= '9') {
		return digit - '0';
	}
	if (digit >= 'A' && digit <= 'F') {
		return digit - 'A' + 10;
	}
	if (digit >= 'a' && digit <= 'f') {
		return digit - 'a' + 10;
	}
	return -1;
}

bool pairing_address_parse(const char* text, uint8_t address[PAIRING_ADDRESS]) {
	if (strlen(text) != PAIRING_ADDRESS_TEXT - 1) {
		return false;
	}
	for (size_t index = 0; index < PAIRING_ADDRESS; index++) {
		const int high = hex_digit(text[index * 3]);
		const int low = hex_digit(text[(index * 3) + 1]);
		const char after = text[(index * 3) + 2];
		if (high < 0 || low < 0 ||
			(index + 1 < PAIRING_ADDRESS && after != ':')) {
			return false;
		}
		address[index] = (uint8_t)((high << 4) | low);
	}
	return true;
}

size_t pairing_save(const Pairing* pairing, char* text, size_t capacity) {
	size_t used = 0;
	text[0] = '\0';
	for (size_t index = 0; index < pairing->paired_count; index++) {
		const PairingDevice* device = &pairing->paired[index];
		char address[PAIRING_ADDRESS_TEXT];
		pairing_address_text(device->address, address);
		const int length =
			snprintf(text + used, capacity - used, "%s %s %s\n", address,
					 pairing_kind_name(device->kind), device->name);
		if (length < 0 || (size_t)length >= capacity - used) {
			text[used] = '\0';
			break;
		}
		used += (size_t)length;
	}
	return used;
}

void pairing_load(Pairing* pairing, const char* text) {
	pairing->paired_count = 0;
	while (*text != '\0' && pairing->paired_count < PAIRING_PAIRED_LIMIT) {
		const size_t line = strcspn(text, "\n");
		char address[PAIRING_ADDRESS_TEXT] = "";
		char kind[10] = "";
		PairingDevice device = {0};
		if (line > PAIRING_ADDRESS_TEXT &&
			sscanf(text, "%17s %9s", address, kind) == 2 &&
			pairing_address_parse(address, device.address)) {
			const size_t start = PAIRING_ADDRESS_TEXT + strlen(kind) + 1;
			const size_t length = line > start ? line - start : 0;
			(void)pairing_sanitize_name(device.name, text + start, length);
			if (device.name[0] == '\0') {
				pairing_address_text(device.address, device.name);
			}
			device.kind = strcmp(kind, "keyboard") == 0 ? PAIRING_KEYBOARD
						  : strcmp(kind, "mouse") == 0  ? PAIRING_MOUSE
														: PAIRING_OTHER;
			store_paired_device(pairing, &device);
		}
		text += line + (text[line] == '\n' ? 1 : 0);
	}
}
