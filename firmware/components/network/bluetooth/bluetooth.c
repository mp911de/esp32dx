#include "bluetooth.h"

#include <stdatomic.h>
#include <string.h>

#include "bluetooth-link.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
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

typedef enum { DO_SCAN, DO_PAIR, DO_CONFIRM, DO_FORGET, DO_DROP } CommandType;

typedef struct {
	CommandType type;
	uint8_t address[PAIRING_ADDRESS];
	PairingKind kind;
	union {
		bool stop_scan;
		bool codes_match;
	};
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
static uint64_t last_heartbeat_ms;
static bool heartbeat_timeout;
static bool transport_failed;
static bool target_connected;
static bool authenticated;

static Connection* find_connection(const uint8_t address[PAIRING_ADDRESS]) {
	for (size_t index = 0; index < CONNECTIONS; index++) {
		if (connections[index].used &&
			memcmp(connections[index].address, address, PAIRING_ADDRESS) == 0) {
			return &connections[index];
		}
	}
	return NULL;
}

static bool is_keyboard(const Connection* link) {
	const PairingDevice* device =
		pairing_find_paired_device(&pairing, link->address);
	return device != NULL && device->kind == PAIRING_KEYBOARD;
}

static void merge_bluetooth_key_event(void* context, int code, bool down) {
	const Connection* link = context;
	input_merge_key_event(INPUT_SOURCE_RADIO + (unsigned)(link - connections),
						  sink.key, sink.context, code, down);
}

static void merge_bluetooth_mouse_event(void* context, int dx, int dy,
										int wheel, unsigned buttons) {
	const Connection* link = context;
	input_merge_mouse_event(INPUT_SOURCE_RADIO + (unsigned)(link - connections),
							sink.mouse, sink.context, dx, dy, wheel, buttons);
}

static void disconnect(Connection* link) {
	input_keyboard_release(&link->keyboard);
	input_mouse_release(&link->mouse);
	link->used = false;
}

static void mark_radio_silent_locked(void) {
	pairing_silent(&pairing);
	for (size_t index = 0; index < CONNECTIONS; index++) {
		if (connections[index].used) {
			input_keyboard_release(&connections[index].keyboard);
			input_mouse_release(&connections[index].mouse);
		}
	}
}

static void mark_device_connected(const Connection* link) {
	const PairingDevice* device =
		pairing_find_paired_device(&pairing, link->address);
	if (device != NULL && !device->connected) {
		pairing_connected(&pairing, link->address, true);
	}
}

static void mark_radio_silent(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	mark_radio_silent_locked();
	xSemaphoreGive(lock);
}

static void save_paired_devices(void) {
	char text[PAIRING_RECORD];
	xSemaphoreTake(lock, portMAX_DELAY);
	(void)pairing_save(&pairing, text, sizeof(text));
	xSemaphoreGive(lock);
	link_save(text);
}

static void load_bonded_devices(void) {
	char text[PAIRING_RECORD] = "";
	link_load(text, sizeof(text));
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

static void execute_command(const Command* command) {
	bool answered = true;
	switch (command->type) {
		case DO_SCAN:
			answered = link_scan();
			break;
		case DO_PAIR:
			if (command->stop_scan) {
				link_scan_stop();
			}
			answered = link_pair(command->address, command->kind);
			break;
		case DO_CONFIRM:
			answered = link_confirm(command->address, command->codes_match);
			if (!command->codes_match) {
				link_cancel(command->address);
			}
			break;
		case DO_FORGET:
			link_forget(command->address);
			save_paired_devices();
			break;
		case DO_DROP:
			link_forget(command->address);
			break;
		default:
			break;
	}
	if (!answered) {
		mark_radio_silent();
	}
}

static void poll_devices(void) {
	uint8_t keyboards[CONNECTIONS][PAIRING_ADDRESS];
	size_t keyboard_count = 0;
	xSemaphoreTake(lock, portMAX_DELAY);
	const uint64_t now = link_now_ms();
	for (size_t index = 0; index < CONNECTIONS; index++) {
		Connection* link = &connections[index];
		if (link->used) {
			input_keyboard_repeat(&link->keyboard, now * 1000U);
			input_mouse_poll(&link->mouse, now * 1000U);
			if (is_keyboard(link)) {
				memcpy(keyboards[keyboard_count++], link->address,
					   PAIRING_ADDRESS);
			}
		}
	}
	const bool scanning = pairing.state == PAIRING_SCANNING;
	uint8_t target[PAIRING_ADDRESS];
	memcpy(target, pairing.target.address, sizeof(target));
	const bool overdue = pairing_expire_if_due(&pairing, now);
	if (!transport_failed && !heartbeat_timeout &&
		now - last_heartbeat_ms > SILENCE_MS) {
		heartbeat_timeout = true;
		mark_radio_silent_locked();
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

static void bluetooth_task(void* unused) {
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
		load_bonded_devices();
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_started(&pairing, started == LINK_READY);
	last_heartbeat_ms = link_now_ms();
	transport_failed = started != LINK_READY;
	xSemaphoreGive(lock);
	atomic_store(&present, started == LINK_READY);
	for (;;) {
		Command command;
		if (xQueueReceive(commands, &command, pdMS_TO_TICKS(POLL_MS)) ==
			pdTRUE) {
			execute_command(&command);
		}
		poll_devices();
	}
}

static bool queue_command(Command command,
						  const uint8_t address[PAIRING_ADDRESS]) {
	if (address != NULL) {
		memcpy(command.address, address, PAIRING_ADDRESS);
	}
	if (xQueueSend(commands, &command, 0) == pdTRUE) {
		return true;
	}
	mark_radio_silent();
	return false;
}

esp_err_t bluetooth_start(InputSink target) {
	sink = target;
	lock = xSemaphoreCreateMutex();
	commands = xQueueCreate(COMMANDS, sizeof(Command));
	if (lock == NULL || commands == NULL) {
		return ESP_ERR_NO_MEM;
	}
	pairing.state = PAIRING_STARTING;
	return xTaskCreatePinnedToCore(bluetooth_task, "radio", TASK_STACK, NULL,
								   PRIORITY_RADIO, NULL, CORE_DEVICES) == pdPASS
			   ? ESP_OK
			   : ESP_ERR_NO_MEM;
}

void bluetooth_status(Pairing* snapshot) {
	if (lock == NULL) {
		*snapshot = (Pairing){.state = PAIRING_ABSENT};
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	*snapshot = pairing;
	xSemaphoreGive(lock);
}

bool bluetooth_scan(void) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool accepted = pairing_scan(&pairing, link_now_ms());
	xSemaphoreGive(lock);
	return accepted && queue_command((Command){.type = DO_SCAN}, NULL);
}

bool bluetooth_pair(const uint8_t address[PAIRING_ADDRESS]) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool scanning = pairing.state == PAIRING_SCANNING;
	const bool accepted = pairing_begin(&pairing, address, link_now_ms());
	target_connected = false;
	authenticated = false;
	const PairingKind kind = pairing.target.kind;
	xSemaphoreGive(lock);
	return accepted &&
		   queue_command(
			   (Command){.type = DO_PAIR, .kind = kind, .stop_scan = scanning},
			   address);
}

bool bluetooth_confirm(const uint8_t address[PAIRING_ADDRESS], bool same) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool accepted = pairing_confirm(&pairing, address, same);
	xSemaphoreGive(lock);
	return accepted &&
		   queue_command((Command){.type = DO_CONFIRM, .codes_match = same},
						 address);
}

bool bluetooth_forget(const uint8_t address[PAIRING_ADDRESS]) {
	if (lock == NULL) {
		return false;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool forgotten = pairing_forget(&pairing, address);
	Connection* link = find_connection(address);
	if (forgotten && link != NULL) {
		disconnect(link);
	}
	xSemaphoreGive(lock);
	return forgotten && queue_command((Command){.type = DO_FORGET}, address);
}

void bluetooth_leds(unsigned ps2_leds) {
	atomic_store(&leds, (ps2_leds & PS2_LED_BITS) | LEDS_UNSENT);
}

bool bluetooth_keyboard_connected(void) {
	bool any = false;
	if (lock != NULL) {
		xSemaphoreTake(lock, portMAX_DELAY);
		for (size_t index = 0; index < CONNECTIONS; index++) {
			any |= connections[index].used && is_keyboard(&connections[index]);
		}
		xSemaphoreGive(lock);
	}
	return any;
}

bool bluetooth_present(void) { return atomic_load(&present); }

void bluetooth_found(const PairingDevice* device) {
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_found(&pairing, device);
	xSemaphoreGive(lock);
}

void bluetooth_scan_done(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	pairing_scan_done(&pairing);
	xSemaphoreGive(lock);
}

bool bluetooth_prompt(const uint8_t address[PAIRING_ADDRESS],
					  PairingPrompt prompt, const char* code) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool aimed =
		pairing.state == PAIRING_PAIRING &&
		memcmp(pairing.target.address, address, PAIRING_ADDRESS) == 0;
	pairing_prompt(&pairing, address, prompt, code);
	xSemaphoreGive(lock);
	return aimed;
}

static void complete_pairing_if_ready(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool done =
		pairing_targets(&pairing, address) && target_connected && authenticated;
	if (done) {
		pairing_finished(&pairing, address, PAIRING_PAIRED);
	}
	xSemaphoreGive(lock);
	if (done) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
		save_paired_devices();
	}
}

void bluetooth_authenticated(const uint8_t address[PAIRING_ADDRESS]) {
	xSemaphoreTake(lock, portMAX_DELAY);
	authenticated |= pairing_targets(&pairing, address);
	xSemaphoreGive(lock);
	complete_pairing_if_ready(address);
}

void bluetooth_finished(const uint8_t address[PAIRING_ADDRESS],
						PairingState outcome) {
	xSemaphoreTake(lock, portMAX_DELAY);
	const bool drop = pairing_targets(&pairing, address) && target_connected;
	Connection* link = drop ? find_connection(address) : NULL;
	if (link != NULL) {
		disconnect(link);
	}
	pairing_finished(&pairing, address, outcome);
	xSemaphoreGive(lock);
	if (drop) {
		(void)queue_command((Command){.type = DO_DROP}, address);
	}
}

void bluetooth_transport(LinkEvent event) {
	xSemaphoreTake(lock, portMAX_DELAY);
	if (event == LINK_FAILED && !transport_failed) {
		transport_failed = true;
		pairing_lost(&pairing);
		for (size_t index = 0; index < CONNECTIONS; index++) {
			if (connections[index].used) {
				disconnect(&connections[index]);
			}
		}
	} else if (event == LINK_HEARTBEAT) {
		last_heartbeat_ms = link_now_ms();
		if (heartbeat_timeout && !transport_failed) {
			heartbeat_timeout = false;
			pairing_radio_recovered(&pairing);
		}
	}
	xSemaphoreGive(lock);
}

void bluetooth_protocol(const uint8_t address[PAIRING_ADDRESS], bool boot) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = find_connection(address);
	if (link != NULL && link->keyboard.protocol != INPUT_PROTOCOL_REPORT) {
		const bool typing = link->keyboard.media.layout.typing;
		const InputProtocol refused =
			typing ? INPUT_PROTOCOL_REPORT : INPUT_PROTOCOL_OTHER;
		input_keyboard_protocol(&link->keyboard,
								boot ? INPUT_PROTOCOL_BOOT : refused);
		if (!boot && !typing) {
			pairing_unreadable(&pairing, address);
		}
	}
	xSemaphoreGive(lock);
}

bool bluetooth_connected(const uint8_t address[PAIRING_ADDRESS], bool connected,
						 const InputDevice* device,
						 const InputKeyboardSetup* setup) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = find_connection(address);
	bool accepted = true;
	if (!connected) {
		pairing_connected(&pairing, address, false);
		if (link != NULL) {
			disconnect(link);
		}
	} else if (link != NULL) {
		mark_device_connected(link);
	} else {
		for (size_t index = 0; link == NULL && index < CONNECTIONS; index++) {
			if (!connections[index].used) {
				link = &connections[index];
			}
		}
		accepted = link != NULL && !transport_failed &&
				   pairing_accepts(&pairing, address);
		target_connected |= accepted && pairing_targets(&pairing, address);
		if (accepted) {
			pairing_connected(&pairing, address, true);
			InputMouseLayout layout;
			if (device->descriptor == NULL ||
				!input_mouse_layout(&layout, device->descriptor,
									device->length)) {
				layout = input_boot_mouse;
			}
			link->used = true;
			memcpy(link->address, address, PAIRING_ADDRESS);
			link->mouse_report = layout.report_id;
			layout.report_id = 0;
			input_keyboard_start(&link->keyboard,
								 (InputSink){.key = merge_bluetooth_key_event,
											 .media = sink.media,
											 .context = link});
			input_keyboard_layout(&link->keyboard, &setup->layout);
			if (setup->protocol != INPUT_PROTOCOL_REPORT) {
				input_keyboard_protocol(&link->keyboard,
										INPUT_PROTOCOL_PENDING);
			}
			input_mouse_start(&link->mouse,
							  (InputSink){.mouse = merge_bluetooth_mouse_event,
										  .context = link},
							  &layout);
		}
	}
	xSemaphoreGive(lock);
	if (connected && accepted) {
		atomic_fetch_or(&leds, LEDS_UNSENT);
		complete_pairing_if_ready(address);
	}
	return accepted;
}

void bluetooth_report(const uint8_t address[PAIRING_ADDRESS], PairingKind usage,
					  uint8_t report_id, const uint8_t* data, size_t length) {
	xSemaphoreTake(lock, portMAX_DELAY);
	Connection* link = find_connection(address);
	const uint64_t now_us = link_now_ms() * 1000U;
	if (link != NULL) {
		mark_device_connected(link);
	}
	if (link != NULL && usage == PAIRING_KEYBOARD) {
		const bool readable =
			link->keyboard.protocol == INPUT_PROTOCOL_REPORT
				? input_keyboard_full_report(&link->keyboard, report_id, data,
											 length, now_us)
				: input_keyboard_report(&link->keyboard, data, length, now_us);
		if (!readable) {
			pairing_unreadable(&pairing, address);
		}
	} else if (link != NULL) {
		if (usage == PAIRING_MOUSE &&
			(link->mouse_report == 0 || link->mouse_report == report_id)) {
			input_mouse_report(&link->mouse, data, length, now_us);
		}
		input_media_report(&link->keyboard.media, report_id, data, length,
						   now_us);
	}
	xSemaphoreGive(lock);
}
