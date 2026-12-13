#include "radio.h"

#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "link.h"
#include "priority.h"

enum {
	CONNECTIONS = 4,
	COMMANDS = 4,
	POLL_MS = 10,
	TASK_STACK = 4096,
	LEDS_UNSENT = 0x100,
	PS2_LED_BITS = 7,
	SILENCE_MS = 6000,
};

typedef enum { DO_SCAN, DO_PAIR, DO_CONFIRM, DO_FORGET, DO_DROP } Doing;

typedef struct {
	Doing doing;
	uint8_t address[PAIRING_ADDRESS];
	PairingKind kind;
	bool flag;
} Command;

typedef struct {
	bool used;
	uint8_t address[PAIRING_ADDRESS];
	InputKeyboard keyboard;
	InputMouse mouse;
	uint8_t mouse_report;
} Connection;

static SemaphoreHandle_t lock;
static QueueHandle_t commands;
static Pairing pairing;
static InputSink sink;
static Connection connections[CONNECTIONS];
static atomic_uint leds;
static atomic_bool present;
static uint64_t heard_at;
static bool deaf;
static bool lost;
static bool opened;
static bool authenticated;

static uint64_t now_ms(void) { return link_now_ms(); }

static Connection* connection(const uint8_t address[PAIRING_ADDRESS]) {
	for (size_t index = 0; index < CONNECTIONS; index++) {
		if (connections[index].used &&
			memcmp(connections[index].address, address, PAIRING_ADDRESS) == 0) {
			return &connections[index];
		}
	}
	return NULL;
}

static bool keyboard_at(const Connection* link) {
	const PairingDevice* device = pairing_paired(&pairing, link->address);
	return device != NULL && device->kind == PAIRING_KEYBOARD;
}

static void connection_key(void* context, int code, bool down) {
	const Connection* link = context;
	input_held_key(INPUT_SOURCE_RADIO + (unsigned)(link - connections),
				   sink.key, sink.context, code, down);
}

static void disconnect(Connection* link) {
	input_keyboard_release(&link->keyboard);
	input_mouse_release(&link->mouse);
	link->used = false;
}

static void lose_locked(void) {
	pairing_silent(&pairing);
	for (size_t index = 0; index < CONNECTIONS; index++) {
		if (connections[index].used) {
			input_keyboard_release(&connections[index].keyboard);
			input_mouse_release(&connections[index].mouse);
		}
	}
}

static void heard_from(const Connection* link) {
	const PairingDevice* device = pairing_paired(&pairing, link->address);
	if (device != NULL && !device->connected) {
		pairing_connected(&pairing, link->address, true);
	}
}

static void lose(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	lose_locked();
	xSemaphoreGive(lock);
}

static void save(void) {
	char text[PAIRING_RECORD];
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)pairing_save(&pairing, text, sizeof(text));
	xSemaphoreGive(lock);
	link_save(text);
}

static void load(void) {
	char text[PAIRING_RECORD] = "";
	(void)link_load(text, sizeof(text));
	Pairing loaded = {0};
	pairing_load(&loaded, text);
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing.paired_count = 0;
	for (size_t index = 0; index < loaded.paired_count; index++) {
		if (link_bonded(loaded.paired[index].address)) {
			pairing.paired[pairing.paired_count++] = loaded.paired[index];
		}
	}
	xSemaphoreGive(lock);
}

static void perform(const Command* command) {
	bool answered = true;
	switch (command->doing) {
		case DO_SCAN:
			answered = link_scan();
			break;
		case DO_PAIR:
			if (command->flag) {
				link_scan_stop();
			}
			answered = link_pair(command->address, command->kind);
			break;
		case DO_CONFIRM:
			answered = link_confirm(command->address, command->flag);
			if (!command->flag) {
				link_cancel(command->address);
			}
			break;
		case DO_FORGET:
			link_forget(command->address);
			save();
			break;
		case DO_DROP:
			link_forget(command->address);
			break;
		default:
			break;
	}
	if (!answered) {
		lose();
	}
}

static void poll(void) {
	link_tend();
	uint8_t keyboards[CONNECTIONS][PAIRING_ADDRESS];
	size_t keyboard_count = 0;
	xSemaphoreTake(lock, portMAX_DELAY);
	const uint64_t now = now_ms();
	for (size_t index = 0; index < CONNECTIONS; index++) {
		Connection* link = &connections[index];
		if (link->used) {
			input_keyboard_poll(&link->keyboard, now * 1000U);
			input_mouse_poll(&link->mouse, now * 1000U);
			if (keyboard_at(link)) {
				memcpy(keyboards[keyboard_count++], link->address,
					   PAIRING_ADDRESS);
			}
		}
	}
	const bool scanning = pairing.state == PAIRING_SCANNING;
	uint8_t target[PAIRING_ADDRESS];
	memcpy(target, pairing.target.address, sizeof(target));
	const bool overdue = pairing_overdue(&pairing, now);
	if (!lost && !deaf && now - heard_at > SILENCE_MS) {
		deaf = true;
		lose_locked();
	}
	xSemaphoreGive(lock);
	if (overdue && scanning) {
		link_scan_stop();
	} else if (overdue) {
		link_cancel(target);
	}
	const unsigned pending = atomic_fetch_and(&leds, ~(unsigned)LEDS_UNSENT);
	if ((pending & LEDS_UNSENT) != 0) {
		const uint8_t report = input_keyboard_leds(pending & PS2_LED_BITS);
		for (size_t index = 0; index < keyboard_count; index++) {
			link_leds(keyboards[index], report);
		}
	}
}

static void run(void* unused) {
	(void)unused;
	const LinkStart started = link_start();
	if (started == LINK_ABSENT) {
		xSemaphoreTake(lock, portMAX_DELAY);
		pairing.state = PAIRING_ABSENT;
		xSemaphoreGive(lock);
		vTaskDelete(NULL);
		return;
	}
	if (started == LINK_READY) {
		load();
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_started(&pairing, started == LINK_READY);
	heard_at = now_ms();
	lost = started != LINK_READY;
	xSemaphoreGive(lock);
	atomic_store(&present, started == LINK_READY);
	for (;;) {
		Command command;
		if (xQueueReceive(commands, &command, pdMS_TO_TICKS(POLL_MS)) ==
			pdTRUE) {
			perform(&command);
		}
		poll();
	}
}

static bool order(Doing doing, const uint8_t address[PAIRING_ADDRESS],
				  PairingKind kind, bool flag) {
	Command command = {.doing = doing, .kind = kind, .flag = flag};
	if (address != NULL) {
		memcpy(command.address, address, PAIRING_ADDRESS);
	}
	if (xQueueSend(commands, &command, 0) == pdTRUE) {
		return true;
	}
	lose();
	return false;
}

esp_err_t radio_bluetooth_start(InputKey* key, InputMove* move, void* context) {
	sink = (InputSink){.key = key, .mouse = move, .context = context};
	lock = xSemaphoreCreateMutex();
	commands = xQueueCreate(COMMANDS, sizeof(Command));
	if (lock == NULL || commands == NULL) {
		return ESP_ERR_NO_MEM;
	}
	pairing.state = PAIRING_STARTING;
	return xTaskCreate(run, "radio", TASK_STACK, NULL, PRIORITY_RADIO, NULL) ==
				   pdPASS
			   ? ESP_OK
			   : ESP_ERR_NO_MEM;
}

void radio_bluetooth_status(Pairing* snapshot) {
	if (lock == NULL) {
		*snapshot = (Pairing){.state = PAIRING_ABSENT};
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	*snapshot = pairing;
	xSemaphoreGive(lock);
}

bool radio_bluetooth_scan(void) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool accepted = pairing_scan(&pairing, now_ms());
	xSemaphoreGive(lock);
	return accepted && order(DO_SCAN, NULL, PAIRING_OTHER, false);
}

bool radio_bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool scanning = pairing.state == PAIRING_SCANNING;
	const bool accepted = pairing_pair(&pairing, address, now_ms());
	opened = false;
	authenticated = false;
	const PairingKind kind = pairing.target.kind;
	xSemaphoreGive(lock);
	return accepted && order(DO_PAIR, address, kind, scanning);
}

bool radio_bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS],
							 bool same) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool accepted = pairing_confirm(&pairing, address, same);
	xSemaphoreGive(lock);
	return accepted && order(DO_CONFIRM, address, PAIRING_OTHER, same);
}

bool radio_bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool forgotten = pairing_forget(&pairing, address);
	Connection* link = connection(address);
	if (forgotten && link != NULL) {
		disconnect(link);
	}
	xSemaphoreGive(lock);
	return forgotten && order(DO_FORGET, address, PAIRING_OTHER, false);
}

void radio_bluetooth_leds(unsigned ps2_leds) {
	atomic_store(&leds, (ps2_leds & PS2_LED_BITS) | LEDS_UNSENT);
}

bool radio_bluetooth_keyboard(void) {
	bool any = false;
	if (lock != NULL) {
		xSemaphoreTake(lock, portMAX_DELAY);
		for (size_t index = 0; index < CONNECTIONS; index++) {
			any |= connections[index].used && keyboard_at(&connections[index]);
		}
		xSemaphoreGive(lock);
	}
	return any;
}

bool radio_present(void) { return atomic_load(&present); }

void radio_found(const PairingDevice* device) {
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_found(&pairing, device);
	xSemaphoreGive(lock);
}

void radio_scan_done(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_scan_done(&pairing);
	xSemaphoreGive(lock);
}

bool radio_prompt(const uint8_t address[PAIRING_ADDRESS], PairingPrompt prompt,
				  const char* code) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool aimed =
		pairing.state == PAIRING_PAIRING &&
		memcmp(pairing.target.address, address, PAIRING_ADDRESS) == 0;
	pairing_prompt(&pairing, address, prompt, code);
	xSemaphoreGive(lock);
	return aimed;
}

static bool aimed_at(const uint8_t address[PAIRING_ADDRESS]) {
	return pairing.state == PAIRING_PAIRING &&
		   memcmp(pairing.target.address, address, PAIRING_ADDRESS) == 0;
}

static void conclude(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool done = aimed_at(address) && opened && authenticated;
	if (done) {
		pairing_finished(&pairing, address, PAIRING_PAIRED);
	}
	xSemaphoreGive(lock);
	if (done) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
		save();
	}
}

void radio_authenticated(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	authenticated |= aimed_at(address);
	xSemaphoreGive(lock);
	conclude(address);
}

void radio_finished(const uint8_t address[PAIRING_ADDRESS],
					PairingState outcome) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool drop = aimed_at(address) && opened;
	Connection* link = drop ? connection(address) : NULL;
	if (link != NULL) {
		disconnect(link);
	}
	pairing_finished(&pairing, address, outcome);
	xSemaphoreGive(lock);
	if (drop) {
		(void)order(DO_DROP, address, PAIRING_OTHER, false);
	}
}

void radio_transport(LinkEvent event) {
	xSemaphoreTake(lock, portMAX_DELAY);
	if (event == LINK_FAILED && !lost) {
		lost = true;
		pairing_lost(&pairing);
		for (size_t index = 0; index < CONNECTIONS; index++) {
			if (connections[index].used) {
				disconnect(&connections[index]);
			}
		}
	} else if (event == LINK_HEARTBEAT) {
		heard_at = now_ms();
		if (deaf && !lost) {
			deaf = false;
			pairing_answers(&pairing);
		}
	}
	xSemaphoreGive(lock);
}

void radio_protocol(const uint8_t address[PAIRING_ADDRESS], bool boot) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = connection(address);
	if (link != NULL) {
		input_keyboard_protocol(
			&link->keyboard, boot ? INPUT_PROTOCOL_BOOT : INPUT_PROTOCOL_OTHER);
	}
	if (link != NULL && !boot) {
		pairing_unreadable(&pairing, address);
	}
	xSemaphoreGive(lock);
}

bool radio_connected(const uint8_t address[PAIRING_ADDRESS], bool connected,
					 const uint8_t* descriptor, size_t length) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = connection(address);
	bool accepted = true;
	if (!connected) {
		pairing_connected(&pairing, address, false);
		if (link != NULL) {
			disconnect(link);
		}
	} else if (link != NULL) {
		heard_from(link);
	} else {
		for (size_t index = 0; link == NULL && index < CONNECTIONS; index++) {
			if (!connections[index].used) {
				link = &connections[index];
			}
		}
		accepted = link != NULL && !lost && pairing_accepts(&pairing, address);
		opened |= accepted && aimed_at(address);
		if (accepted) {
			pairing_connected(&pairing, address, true);
			InputMouseLayout layout = input_boot_mouse;
			if (descriptor == NULL ||
				!input_mouse_layout(&layout, descriptor, length)) {
				layout = input_boot_mouse;
			}
			link->used = true;
			memcpy(link->address, address, PAIRING_ADDRESS);
			link->mouse_report = layout.report_id;
			layout.report_id = 0;
			input_keyboard_start(
				&link->keyboard,
				(InputSink){.key = connection_key, .context = link});
			input_keyboard_protocol(&link->keyboard, INPUT_PROTOCOL_PENDING);
			input_mouse_start(&link->mouse, sink, &layout);
		}
	}
	xSemaphoreGive(lock);
	if (connected && accepted) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
		conclude(address);
	}
	return accepted;
}

void radio_report(const uint8_t address[PAIRING_ADDRESS], PairingKind usage,
				  uint8_t report_id, const uint8_t* data, size_t length) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = connection(address);
	const uint64_t now_us = now_ms() * 1000U;
	if (link != NULL) {
		heard_from(link);
	}
	if (link != NULL && usage == PAIRING_KEYBOARD) {
		if (!input_keyboard_report(&link->keyboard, data, length, now_us)) {
			pairing_unreadable(&pairing, address);
		}
	} else if (link != NULL && usage == PAIRING_MOUSE &&
			   (link->mouse_report == 0 || link->mouse_report == report_id)) {
		input_mouse_report(&link->mouse, data, length, now_us);
	}
	xSemaphoreGive(lock);
}
