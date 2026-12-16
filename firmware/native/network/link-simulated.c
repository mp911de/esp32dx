#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "bluetooth-link.h"
#include "priority.h"

enum {
	DEVICES = 24,
	LINE = 8192,
	DESCRIPTOR = 256,
	REPORT = 16,
	PATH = 512,
	TICK_MS = 10,
	ANSWER_MS = 300,
	FOUND_EVERY_MS = 250,
	LATE_MS = 1000,
	HEARTBEAT_MS = 1000,
	KEY_EVERY_MS = 20,
	MOUSE_EVERY_MS = 10,
	ADVANCE_STEP_MS = 500,
	TASK_STACK = 16384,
};

typedef enum {
	OUTCOME_WORKS,
	OUTCOME_PASSKEY,
	OUTCOME_PIN,
	OUTCOME_REFUSE,
	OUTCOME_TIMEOUT,
	OUTCOME_GONE,
	OUTCOME_COMPARE,
	OUTCOME_LATE,
	OUTCOME_UNAUTH
} Outcome;

typedef struct {
	PairingDevice device;
	Outcome outcome;
	bool bonded;
	bool connected;
	bool noboot;
	uint8_t descriptor[DESCRIPTOR];
	size_t descriptor_length;
} Simulated;

static const char* const OUTCOMES[] = {"works",   "passkey", "pin",
									   "refuse",  "timeout", "gone",
									   "compare", "late",    "unauth"};

static SemaphoreHandle_t lock;
static FILE* script;
static char stored_path[PATH];
static Simulated devices[DEVICES];
static size_t device_count;
static bool silent;
static bool lost;
static Simulated* late;
static uint64_t late_at;
static uint64_t beat_at;
static bool scanning;
static bool endless;
static uint64_t scan_started;
static size_t announced;
static Simulated* pairing;
static uint64_t pair_started;
static bool prompted;
static char code[PAIRING_CODE];
static Pairing stored;
static _Atomic uint64_t ahead;
static uint64_t advancing;

uint64_t link_now_ms(void) {
	return (uint64_t)pdTICKS_TO_MS(xTaskGetTickCount()) + atomic_load(&ahead);
}

static Simulated* find(const uint8_t address[PAIRING_ADDRESS]) {
	for (size_t index = 0; index < device_count; index++) {
		if (memcmp(devices[index].device.address, address, PAIRING_ADDRESS) ==
			0) {
			return &devices[index];
		}
	}
	return NULL;
}

static Simulated* named(const char* text) {
	uint8_t address[PAIRING_ADDRESS];
	return pairing_address_parse(text, address) ? find(address) : NULL;
}

static void reject(const Simulated* device) {
	char address[PAIRING_ADDRESS_TEXT];
	pairing_address_text(device->device.address, address);
	printf("Bluetooth rejected %s\n", address);
	fflush(stdout);
}

static bool connect(Simulated* device) {
	device->bonded = true;
	device->connected = true;
	const InputDevice input = {.descriptor = device->descriptor,
							   .length = device->descriptor_length};
	InputKeyboardSetup setup;
	input_keyboard_detect(&setup, &input);
	if (bluetooth_connected(device->device.address, true, &input, &setup)) {
		if (device->device.kind == PAIRING_KEYBOARD) {
			bluetooth_protocol(device->device.address, !device->noboot);
		}
		return true;
	}
	char address[PAIRING_ADDRESS_TEXT];
	pairing_address_text(device->device.address, address);
	printf("Bluetooth closed %s: connection not accepted\n", address);
	device->bonded = false;
	device->connected = false;
	return false;
}

static void succeed(Simulated* device) {
	bluetooth_authenticated(device->device.address);
	(void)connect(device);
}

static void define(char* rest) {
	char address[PAIRING_ADDRESS_TEXT];
	char kind[10];
	char outcome[10];
	int signal = 0;
	int used = 0;
	if (device_count == DEVICES || sscanf(rest, "%17s %9s %d %9s %n", address,
										  kind, &signal, outcome, &used) != 4) {
		printf("Bluetooth script: device line not understood: %s\n", rest);
		return;
	}
	Simulated* device = &devices[device_count];
	*device = (Simulated){.device.signal = signal};
	if (!pairing_address_parse(address, device->device.address)) {
		return;
	}
	device->device.kind = strcmp(kind, "keyboard") == 0 ? PAIRING_KEYBOARD
						  : strcmp(kind, "mouse") == 0  ? PAIRING_MOUSE
														: PAIRING_OTHER;
	for (size_t index = 0; index < sizeof(OUTCOMES) / sizeof(OUTCOMES[0]);
		 index++) {
		if (strcmp(outcome, OUTCOMES[index]) == 0) {
			device->outcome = (Outcome)index;
		}
	}
	(void)pairing_sanitize_name(device->device.name, rest + used, strlen(rest + used));
	device->bonded = pairing_find_paired_device(&stored, device->device.address) != NULL;
	device_count++;
}

static size_t parse_hex(const char* text, uint8_t* bytes, size_t capacity) {
	size_t length = 0;
	while (length < capacity && text[length * 2] != '\0' &&
		   text[(length * 2) + 1] != '\0') {
		unsigned value = 0;
		if (sscanf(text + (length * 2), "%2x", &value) != 1) {
			break;
		}
		bytes[length++] = (uint8_t)value;
	}
	return length;
}

static void send(Simulated* device, PairingKind usage, char* reports,
				 uint32_t every_ms) {
	for (char* token = strtok(reports, ","); token != NULL;
		 token = strtok(NULL, ",")) {
		char* star = strchr(token, '*');
		const long count = star != NULL ? strtol(star + 1, NULL, 10) : 1;
		if (star != NULL) {
			*star = '\0';
		}
		uint8_t report[REPORT];
		const size_t length = parse_hex(token, report, sizeof(report));
		const bool numbered = device->descriptor_length != 0 && length > 0;
		for (long repeat = 0; repeat < count; repeat++) {
			if (silent) {
				continue;
			}
			bluetooth_report(
				device->device.address, usage, numbered ? report[0] : 0,
				report + (numbered ? 1 : 0), length - (numbered ? 1 : 0));
			xSemaphoreGive(lock);
			vTaskDelay(pdMS_TO_TICKS(every_ms));
			xSemaphoreTake(lock, portMAX_DELAY);
		}
	}
}

static void typed(Simulated* device, const char* entered) {
	if (device != pairing || !prompted) {
		return;
	}
	pairing = NULL;
	if (strcmp(entered, code) == 0) {
		succeed(device);
	} else {
		bluetooth_finished(device->device.address, PAIRING_WRONG_CODE);
	}
}

static void perform(char* line) {
	line[strcspn(line, "\r\n")] = '\0';
	char verb[16] = "";
	char subject[PAIRING_ADDRESS_TEXT] = "";
	int used = 0;
	if (sscanf(line, "%15s %17s %n", verb, subject, &used) < 2) {
		return;
	}
	char* rest = line + used;
	Simulated* device = named(subject);
	if (strcmp(verb, "device") == 0) {
		define(line + strlen("device "));
	} else if (strcmp(verb, "advance") == 0) {
		advancing += strtoull(subject, NULL, 10);
	} else if (strcmp(verb, "radio") == 0) {
		silent = lost || strcmp(subject, "answers") != 0;
		if (!lost && strcmp(subject, "lost") == 0) {
			lost = true;
			for (size_t index = 0; index < device_count; index++) {
				devices[index].connected = false;
			}
			bluetooth_transport(LINK_FAILED);
		}
	} else if (strcmp(verb, "scan") == 0) {
		endless = strcmp(subject, "endless") == 0;
	} else if (device == NULL) {
		printf("Bluetooth script: no device %s\n", subject);
	} else if (strcmp(verb, "descriptor") == 0) {
		device->descriptor_length =
			parse_hex(rest, device->descriptor, sizeof(device->descriptor));
	} else if (strcmp(verb, "typed") == 0) {
		typed(device, rest);
	} else if (strcmp(verb, "keys") == 0) {
		send(device, PAIRING_KEYBOARD, rest, KEY_EVERY_MS);
	} else if (strcmp(verb, "mouse") == 0) {
		send(device, PAIRING_MOUSE, rest, MOUSE_EVERY_MS);
	} else if (strcmp(verb, "noboot") == 0) {
		device->noboot = true;
	} else if (strcmp(verb, "off") == 0 && device->connected) {
		device->connected = false;
		bluetooth_connected(device->device.address, false, NULL, NULL);
	} else if (strcmp(verb, "on") == 0 && device->bonded &&
			   !device->connected) {
		connect(device);
	}
	fflush(stdout);
}

static void read_script(void) {
	static char line[LINE];
	for (;;) {
		const long start = ftell(script);
		if (fgets(line, sizeof(line), script) == NULL) {
			clearerr(script);
			return;
		}
		if (strchr(line, '\n') == NULL) {
			(void)fseek(script, start, SEEK_SET);
			return;
		}
		perform(line);
	}
}

static void announce(uint64_t now) {
	if (!scanning || silent) {
		return;
	}
	while (announced < device_count &&
		   now - scan_started >= (announced + 1) * FOUND_EVERY_MS) {
		const Simulated* device = &devices[announced++];
		if (!device->bonded) {
			bluetooth_found(&device->device);
		}
	}
	if (!endless && now - scan_started >= (device_count + 2) * FOUND_EVERY_MS) {
		scanning = false;
		bluetooth_scan_done();
	}
}

static void answer(uint64_t now) {
	if (late != NULL && !silent && now >= late_at) {
		succeed(late);
		late = NULL;
	}
	if (pairing == NULL || silent || now - pair_started < ANSWER_MS) {
		return;
	}
	Simulated* device = pairing;
	const uint8_t* address = device->device.address;
	switch (device->outcome) {
		case OUTCOME_WORKS:
			pairing = NULL;
			succeed(device);
			break;
		case OUTCOME_PASSKEY:
		case OUTCOME_PIN:
		case OUTCOME_COMPARE:
			if (!prompted) {
				prompted = true;
				(void)snprintf(code, sizeof(code), "%06u",
							   (unsigned)((now * 2654435761U) % 1000000U));
				PairingPrompt prompt = PAIRING_PROMPT_PASSKEY;
				if (device->outcome == OUTCOME_PIN) {
					prompt = PAIRING_PROMPT_PIN;
				} else if (device->outcome == OUTCOME_COMPARE) {
					prompt = PAIRING_PROMPT_COMPARE;
				}
				if (!bluetooth_prompt(address, prompt, code)) {
					pairing = NULL;
				}
			}
			break;
		case OUTCOME_REFUSE:
			pairing = NULL;
			bluetooth_finished(address, PAIRING_REFUSED);
			break;
		case OUTCOME_TIMEOUT:
			pairing = NULL;
			break;
		case OUTCOME_LATE:
			pairing = NULL;
			late = device;
			late_at = pair_started + PAIRING_TIMEOUT_MS + LATE_MS;
			break;
		case OUTCOME_UNAUTH:
			pairing = NULL;
			(void)connect(device);
			bluetooth_finished(address, PAIRING_REFUSED);
			break;
		case OUTCOME_GONE:
			pairing = NULL;
			bluetooth_connected(address, false, NULL, NULL);
			break;
		default:
			break;
	}
}

static void simulate(void* unused) {
	(void)unused;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(TICK_MS));
		xSemaphoreTake(lock, portMAX_DELAY);
		read_script();
		const uint64_t step =
			advancing < ADVANCE_STEP_MS ? advancing : ADVANCE_STEP_MS;
		advancing -= step;
		atomic_fetch_add(&ahead, step);
		if (step > 0 && advancing == 0) {
			printf("Bluetooth clock ahead by %" PRIu64 " ms\n",
				   (uint64_t)atomic_load(&ahead));
			fflush(stdout);
		}
		const uint64_t now = link_now_ms();
		announce(now);
		answer(now);
		if (!silent && now >= beat_at) {
			beat_at = now + HEARTBEAT_MS;
			bluetooth_transport(LINK_HEARTBEAT);
		}
		xSemaphoreGive(lock);
	}
}

LinkStart link_start(void) {
	const char* path = getenv("ESP386_RADIO");
	if (path == NULL || path[0] == '\0') {
		return LINK_ABSENT;
	}
	script = fopen(path, "r");
	lock = xSemaphoreCreateMutex();
	if (script == NULL || lock == NULL) {
		printf("Bluetooth script %s cannot be read.\n", path);
		return LINK_SILENT;
	}
	(void)snprintf(stored_path, sizeof(stored_path), "%s.paired", path);
	char text[PAIRING_RECORD] = "";
	FILE* file = fopen(stored_path, "r");
	if (file != NULL) {
		text[fread(text, 1, sizeof(text) - 1, file)] = '\0';
		(void)fclose(file);
	}
	pairing_load(&stored, text);
	xSemaphoreTake(lock, portMAX_DELAY);
	read_script();
	const bool answers = !silent;
	xSemaphoreGive(lock);
	xTaskCreate(simulate, "radio sim", TASK_STACK, NULL, PRIORITY_MAC, NULL);
	printf("Bluetooth simulated from %s.\n", path);
	return answers ? LINK_READY : LINK_SILENT;
}

bool link_scan(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool answers = !lost;
	if (answers) {
		scanning = true;
		scan_started = link_now_ms();
		announced = 0;
	}
	xSemaphoreGive(lock);
	return answers;
}

void link_scan_stop(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	scanning = false;
	printf("Bluetooth scan stopped after %" PRIu64 " ms\n",
		   link_now_ms() - scan_started);
	fflush(stdout);
	xSemaphoreGive(lock);
}

bool link_pair(const uint8_t address[PAIRING_ADDRESS], PairingKind kind) {
	(void)kind;
	xSemaphoreTake(lock, portMAX_DELAY);
	Simulated* device = find(address);
	const bool answers = !lost && device != NULL;
	if (answers) {
		pairing = device;
		pair_started = link_now_ms();
		prompted = false;
		char text[PAIRING_ADDRESS_TEXT];
		pairing_address_text(address, text);
		printf("Bluetooth pair %s\n", text);
		fflush(stdout);
	}
	xSemaphoreGive(lock);
	return answers;
}

bool link_confirm(const uint8_t address[PAIRING_ADDRESS], bool same) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Simulated* device = find(address);
	const bool answers = !lost;
	if (answers && !silent && device != NULL && device == pairing && prompted) {
		pairing = NULL;
		if (same) {
			succeed(device);
		} else {
			reject(device);
			bluetooth_finished(address, PAIRING_WRONG_CODE);
		}
	}
	xSemaphoreGive(lock);
	return answers;
}

void link_cancel(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	if (pairing != NULL && pairing == find(address)) {
		if (prompted && pairing->outcome == OUTCOME_COMPARE) {
			reject(pairing);
		}
		pairing = NULL;
	}
	xSemaphoreGive(lock);
}

void link_forget(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Simulated* device = find(address);
	if (device != NULL) {
		device->bonded = false;
		device->connected = false;
	}
	xSemaphoreGive(lock);
}

void link_leds(const uint8_t address[PAIRING_ADDRESS], uint8_t report) {
	char text[PAIRING_ADDRESS_TEXT];
	pairing_address_text(address, text);
	printf("Bluetooth LEDs %s: output report %02X\n", text, report);
	fflush(stdout);
}

bool link_bonded(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const Simulated* device = find(address);
	const bool bonded = device != NULL && device->bonded;
	xSemaphoreGive(lock);
	return bonded;
}

void link_load(char* text, size_t capacity) {
	(void)pairing_save(&stored, text, capacity);
}

void link_save(const char* text) {
	FILE* file = fopen(stored_path, "w");
	if (file != NULL) {
		(void)fputs(text, file);
		(void)fclose(file);
	}
}
