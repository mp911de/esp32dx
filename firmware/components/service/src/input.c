#include "input.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_random.h"
#include "freertos/FreeRTOS.h"
#include "freertos/timers.h"
#include "internal.h"

enum {
	KEY_CODE_MAX = 255,
	KEYS_PER_REQUEST = 64,
	CLIENTS = 8,
	SCRIPT = -1,
	LEASE_MS = 10000,
	LEASE_CHECK_MS = 1000
};

typedef struct {
	bool used;
	int socket;
	unsigned buttons;
	uint8_t held[(KEY_CODE_MAX + 8) / 8];
} Client;

static Client clients[CLIENTS] = {{.used = true, .socket = SCRIPT}};
static TimerHandle_t lease;
static TickType_t posted;
static atomic_bool leased;
static char owner[17];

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

static void renew(void) {
	posted = xTaskGetTickCount();
	atomic_store(&leased, owner[0] || holds_any(&clients[0]));
}

static void end_session(void) {
	release(&clients[0]);
	owner[0] = '\0';
	atomic_store(&leased, false);
}

static void expire_session_if_due(void* unused) {
	(void)unused;
	if (atomic_load(&leased) &&
		xTaskGetTickCount() - posted >= pdMS_TO_TICKS(LEASE_MS)) {
		end_session();
	}
}

static void lease_check(TimerHandle_t timer) {
	(void)timer;
	if (atomic_load(&leased)) {
		(void)httpd_queue_work(service_server, expire_session_if_due, NULL);
	}
}

void service_input_closed(int socket) {
	for (size_t index = 0; index < CLIENTS; index++) {
		Client* client = &clients[index];
		if (!client->used || client->socket != socket || socket == SCRIPT) {
			continue;
		}
		client->used = false;
		release(client);
	}
}

static bool owns_input(httpd_req_t* request) {
	expire_session_if_due(NULL);
	const char* query = NULL;
	size_t length = 0;
	char supplied[sizeof(owner)];
	if (httpd_req_get_url_query_str_ptr(request, &query, &length) != ESP_OK) {
		return !owner[0];
	}
	const esp_err_t found =
		httpd_query_key_value(query, "owner", supplied, sizeof(supplied));
	return owner[0] ? found == ESP_OK && strcmp(owner, supplied) == 0
					: found == ESP_ERR_NOT_FOUND;
}

static esp_err_t conflict(httpd_req_t* request) {
	return httpd_resp_send_custom_err(
		request, "409 Conflict",
		"Remote input is busy or the session expired.");
}

static esp_err_t invalid_action(httpd_req_t* request) {
	return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
							   "Give action=acquire, renew or release.");
}

static esp_err_t session(httpd_req_t* request) {
	char action[16];
	if (!service_query_text(request, "action", action, sizeof(action))) {
		return invalid_action(request);
	}
	if (!owns_input(request)) {
		return conflict(request);
	}
	if (strcmp(action, "acquire") == 0) {
		if (owner[0]) {
			return conflict(request);
		}
		for (size_t index = 0; index < CLIENTS; index++) {
			if (holds_any(&clients[index])) {
				return conflict(request);
			}
		}
		(void)snprintf(owner, sizeof(owner), "%08x%08x", (unsigned)esp_random(),
					   (unsigned)esp_random());
	} else if (!owner[0]) {
		return conflict(request);
	} else if (strcmp(action, "release") == 0) {
		end_session();
		return service_reply_json(request, "{\"ok\":true}");
	} else if (strcmp(action, "renew") != 0) {
		return invalid_action(request);
	}
	renew();
	char json[64];
	(void)snprintf(json, sizeof(json), "{\"owner\":\"%s\",\"ttl_ms\":%d}",
				   owner, LEASE_MS);
	return service_reply_json(request, json);
}

static bool send_keys(const char* codes) {
	int events[KEYS_PER_REQUEST];
	int count = 0;
	while (*codes != '\0') {
		char* end = NULL;
		const long code = strtol(codes, &end, 10);
		if (end == codes || code == 0 || code < -KEY_CODE_MAX ||
			code > KEY_CODE_MAX || count == KEYS_PER_REQUEST ||
			(*end != '\0' && *end != ',')) {
			return false;
		}
		events[count++] = (int)code;
		codes = *end == ',' ? end + 1 : end;
		if (*end == ',' && *codes == '\0') {
			return false;
		}
	}
	for (int index = 0; index < count; index++) {
		press(&clients[0], abs(events[index]), events[index] > 0);
	}
	return count > 0;
}

static esp_err_t keys(httpd_req_t* request) {
	if (!owns_input(request)) {
		return conflict(request);
	}
	const char* query = NULL;
	size_t length = 0;
	char codes[KEYS_PER_REQUEST * 5];
	if (httpd_req_get_url_query_str_ptr(request, &query, &length) != ESP_OK ||
		httpd_query_key_value(query, "codes", codes, sizeof(codes)) != ESP_OK ||
		!send_keys(codes)) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"codes=30,-30 lists key codes, a negative code is a release");
	}
	renew();
	return service_reply_json(request, "{\"ok\":true}");
}

static esp_err_t mouse(httpd_req_t* request) {
	if (!owns_input(request)) {
		return conflict(request);
	}
	int dx = 0;
	int dy = 0;
	int wheel = 0;
	int buttons = 0;
	const bool has_dx = service_query_int(request, "dx", &dx);
	const bool has_dy = service_query_int(request, "dy", &dy);
	const bool has_wheel = service_query_int(request, "wheel", &wheel);
	const bool has_buttons = service_query_int(request, "buttons", &buttons);
	if (!(has_dx || has_dy || has_wheel || has_buttons) || buttons < 0 ||
		buttons > 7) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"dx, dy, wheel move the mouse, buttons=0..7 sets the buttons");
	}
	move_mouse(&clients[0], dx, dy, wheel, (unsigned)buttons);
	renew();
	return service_reply_json(request, "{\"ok\":true}");
}

bool service_input_line(int socket, const char* text) {
	expire_session_if_due(NULL);
	if (owner[0]) {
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

static esp_err_t stream(httpd_req_t* request) {
	char text[64] = {0};
	httpd_ws_frame_t frame = {.payload = (uint8_t*)text};
	const esp_err_t result =
		httpd_ws_recv_frame(request, &frame, sizeof(text) - 1);
	if (result != ESP_OK || frame.type != HTTPD_WS_TYPE_TEXT) {
		return result;
	}
	return service_input_line(httpd_req_to_sockfd(request), text) ? ESP_OK
																  : ESP_FAIL;
}

esp_err_t service_input_register(void) {
	static StaticTimer_t lease_memory;
	if (lease == NULL) {
		lease = xTimerCreateStatic("key lease", pdMS_TO_TICKS(LEASE_CHECK_MS),
								   pdTRUE, NULL, lease_check, &lease_memory);
	}
	esp_err_t result = lease != NULL && xTimerStart(lease, 0) == pdPASS
						   ? ESP_OK
						   : ESP_ERR_NO_MEM;
	if (result == ESP_OK) {
		result = service_register("/api/v1/input/session", HTTP_POST, session);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/input/keys", HTTP_POST, keys);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/input/mouse", HTTP_POST, mouse);
	}
	if (result == ESP_OK) {
		result = service_register_stream("/api/v1/input", NULL, stream);
	}
	return result;
}
