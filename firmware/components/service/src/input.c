#include "input.h"

#include <inttypes.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "input-queue.h"
#include "internal.h"

enum { KEY_CODE_MAX = 255, CLIENTS = 8, NOBODY = -1 };

static const char NOT_RUNNING[] = "The Guest does not run.";

typedef struct {
	bool used;
	int socket;
	unsigned buttons;
	uint8_t held[(KEY_CODE_MAX + 8) / 8];
} Client;

static Client clients[CLIENTS];
EXT_RAM_BSS_ATTR static InputMessage messages[INPUT_SLOTS];
static InputQueue queue = {.messages = messages};
static atomic_bool guest_runs;
static int owner = NOBODY;

static bool holding(const Client* client, int code) {
	return (client->held[code / 8] & (1U << (code % 8))) != 0;
}

static bool held_elsewhere(int code) {
	for (size_t index = 0; index < CLIENTS; index++) {
		if (clients[index].used && holding(&clients[index], code)) {
			return true;
		}
	}
	return false;
}

static Client* find_or_create_client(int socket) {
	Client* free_slot = NULL;
	for (size_t index = 0; index < CLIENTS; index++) {
		if (clients[index].used && clients[index].socket == socket) {
			return &clients[index];
		}
		if (!clients[index].used && free_slot == NULL) {
			free_slot = &clients[index];
		}
	}
	if (free_slot != NULL) {
		*free_slot = (Client){.used = true, .socket = socket};
	}
	return free_slot;
}

static void send_key(int code, bool down) {
	input_merge_key_event(INPUT_SOURCE_SERVICE, service_system->key,
						  service_system->context, code, down);
}

static void press(Client* client, int code, bool down) {
	if (down) {
		client->held[code / 8] |= (uint8_t)(1U << (code % 8));
	} else {
		client->held[code / 8] &= (uint8_t)~(1U << (code % 8));
	}
	if (down || !held_elsewhere(code)) {
		send_key(code, down);
	}
}

static void move_mouse(Client* client, int dx, int dy, int wheel,
					   unsigned buttons) {
	client->buttons = buttons;
	for (size_t index = 0; index < CLIENTS; index++) {
		buttons |= clients[index].buttons;
	}
	input_merge_mouse_event(INPUT_SOURCE_SERVICE, service_system->mouse,
							service_system->context, dx, dy, wheel, buttons);
}

static void release(Client* client) {
	if (client->buttons) {
		move_mouse(client, 0, 0, 0, 0);
	}
	uint8_t held[sizeof(client->held)];
	memcpy(held, client->held, sizeof(held));
	memset(client->held, 0, sizeof(client->held));
	for (int code = 0; code <= KEY_CODE_MAX; code++) {
		if ((held[code / 8] & (1U << (code % 8))) != 0 &&
			!held_elsewhere(code)) {
			send_key(code, false);
		}
	}
}

static bool holds_any(const Client* client) {
	for (size_t index = 0; index < sizeof(client->held); index++) {
		if (client->held[index] != 0) {
			return true;
		}
	}
	return client->buttons != 0;
}

static bool input_idle(void) {
	for (size_t index = 0; index < CLIENTS; index++) {
		if (holds_any(&clients[index])) {
			return false;
		}
	}
	return true;
}

void service_input_closed(int socket) {
	if (socket == owner) {
		owner = NOBODY;
		input_queue_close(&queue);
	}
	for (size_t index = 0; index < CLIENTS; index++) {
		Client* client = &clients[index];
		if (client->used && client->socket == socket) {
			client->used = false;
			release(client);
		}
	}
}

void service_input_keep(void) {
	if (owner != NOBODY) {
		(void)httpd_sess_update_lru_counter(service_server, owner);
	}
}

void service_input_run(const InputPort* port, bool live, uint64_t now_us) {
	atomic_store(&guest_runs, live);
	if (!live) {
		service_input_stop(NOT_RUNNING);
	}
	input_queue_run(&queue, port, now_us);
}

void service_input_stop(const char* reason) {
	input_queue_stop(&queue, reason);
}

static esp_err_t send_text(int socket, const char* json) {
	httpd_ws_frame_t frame = {.final = true,
							  .type = HTTPD_WS_TYPE_TEXT,
							  .payload = (uint8_t*)json,
							  .len = strlen(json)};
	return httpd_ws_send_frame_async(service_server, socket, &frame);
}

static esp_err_t answer(int socket, uint64_t id, const char* error) {
	char json[160];
	if (error == NULL) {
		(void)snprintf(json, sizeof(json), "{\"id\":%" PRIu64 ",\"done\":true}",
					   id);
	} else if (id != 0) {
		(void)snprintf(json, sizeof(json),
					   "{\"id\":%" PRIu64 ",\"error\":\"%s\"}", id, error);
	} else {
		(void)snprintf(json, sizeof(json), "{\"error\":\"%s\"}", error);
	}
	return send_text(socket, json);
}

bool service_input_ready(void) { return input_queue_answers(&queue); }

void service_input_flush(void) {
	const InputMessage* message = NULL;
	while ((message = input_queue_answer(&queue)) != NULL) {
		if (answer(owner, message->id, message->error) != ESP_OK) {
			(void)httpd_sess_trigger_close(service_server, owner);
			service_input_closed(owner);
		}
	}
}

static esp_err_t opened(httpd_req_t* request) {
	const int socket = httpd_req_to_sockfd(request);
	if (owner != NOBODY || !input_idle()) {
		(void)answer(socket, 0, "Remote input is busy.");
		return ESP_FAIL;
	}
	const esp_err_t result = send_text(socket, "{\"ready\":true}");
	if (result == ESP_OK) {
		owner = socket;
	}
	return result;
}

static esp_err_t accept_message(int socket, const char* text, size_t length) {
	InputMessage* message = input_queue_draft(&queue);
	switch (input_message_read(message, text, length)) {
		case INPUT_REQUEST_INVALID:
			return answer(socket, message->id, message->error);
		case INPUT_REQUEST_CANCEL:
			input_queue_cancel(&queue);
			return ESP_OK;
		case INPUT_REQUEST_STEPS:
			break;
	}
	if (!atomic_load(&guest_runs)) {
		return answer(socket, message->id, NOT_RUNNING);
	}
	return input_queue_add(&queue)
			   ? ESP_OK
			   : answer(socket, message->id, "The input queue is full.");
}

static esp_err_t received(httpd_req_t* request) {
	char text[INPUT_TEXT + 1];
	const int socket = httpd_req_to_sockfd(request);
	httpd_ws_frame_t frame = {.payload = (uint8_t*)text};
	esp_err_t result = httpd_ws_recv_frame(request, &frame, 0);
	while (result == ESP_OK && frame.left_len > 0) {
		result = httpd_ws_recv_frame_part(request, &frame, INPUT_TEXT);
	}
	if (result != ESP_OK || frame.type == HTTPD_WS_TYPE_PONG ||
		socket != owner) {
		return result;
	}
	if (frame.type != HTTPD_WS_TYPE_TEXT || !frame.final ||
		frame.len > INPUT_TEXT) {
		return answer(socket, 0,
					  "A message is one text frame with at most 4096 bytes.");
	}
	text[frame.len] = '\0';
	return accept_message(socket, text, frame.len);
}

bool service_input_line(int socket, const char* text) {
	if (owner != NOBODY) {
		return false;
	}
	Client* client = find_or_create_client(socket);
	if (client == NULL) {
		return false;
	}
	int a = 0;
	int b = 0;
	int c = 0;
	int d = 0;
	if (sscanf(text, "k %d %d", &a, &b) == 2 && a > 0 && a <= KEY_CODE_MAX) {
		press(client, a, b != 0);
	} else if (sscanf(text, "m %d %d %d %d", &a, &b, &c, &d) == 4 && d >= 0 &&
			   d <= 7) {
		move_mouse(client, a, b, c, (unsigned)d);
	}
	return true;
}

esp_err_t service_input_register(void) {
	return service_register_stream("/api/v1/input", opened, received);
}
