#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"

enum { LINE = 256, PERIOD_MS = 1000, PANELS = 4, EVERYONE = -1 };

typedef struct {
	const char* name;
	ServicePanel build;
	uint32_t sent;
} Topic;

typedef struct {
	const char* name;
	const char* title;
	ServicePanel build;
} Panel;

typedef struct {
	int socket;
	unsigned panels;
} Client;

static size_t list_panels(char* json, size_t capacity);

static Topic topics[] = {{.name = "panels", .build = list_panels},
						 {.name = "status", .build = service_status_json},
						 {.name = "wifi", .build = service_wifi_json},
						 {.name = "bluetooth", .build = service_bluetooth_json},
						 {.name = "job", .build = service_job_json}};
static Panel panels[PANELS];
static size_t panel_count;
static Client clients[SERVICE_STREAMS];
static atomic_int listeners;
static atomic_uint flushed;
EXT_RAM_BSS_ATTR static char message[SERVICE_MESSAGE];

bool service_panel_add(const char* name, const char* title,
					   ServicePanel build) {
	if (panel_count == PANELS) {
		return false;
	}
	panels[panel_count++] = (Panel){name, title, build};
	return true;
}

static size_t list_panels(char* json, size_t capacity) {
	size_t used = service_json_append(json, capacity, 0, "[");
	for (size_t index = 0; index < panel_count; index++) {
		used = service_json_append(json, capacity, used, "%s[\"%s\",\"%s\"]",
								   index > 0 ? "," : "", panels[index].name,
								   panels[index].title);
	}
	used = service_json_append(json, capacity, used, "]");
	return used < capacity ? used : 0;
}

static size_t compose(const char* name, ServicePanel build) {
	const size_t head = service_json_append(message, SERVICE_MESSAGE, 0,
											"{\"t\":\"%s\",\"d\":", name);
	const size_t body = build(message + head, sizeof(message) - head - 2);
	if (body == 0) {
		return 0;
	}
	message[head + body] = '}';
	message[head + body + 1] = '\0';
	return head + body + 1;
}

static uint32_t digest(size_t length) {
	uint32_t hash = 2166136261U;
	for (size_t index = 0; index < length; index++) {
		hash = (hash ^ (uint8_t)message[index]) * 16777619U;
	}
	return hash;
}

static void forget(Client* client) {
	*client = (Client){0};
	atomic_fetch_sub(&listeners, 1);
}

static void publish(size_t length, int panel) {
	for (size_t slot = 0; length != 0 && slot < SERVICE_STREAMS; slot++) {
		Client* client = &clients[slot];
		if (client->socket == 0 ||
			(panel != EVERYONE && (client->panels & (1U << panel)) == 0)) {
			continue;
		}
		httpd_ws_frame_t frame = {.final = true,
								  .type = HTTPD_WS_TYPE_TEXT,
								  .payload = (uint8_t*)message,
								  .len = length};
		if (httpd_ws_send_frame_async(service_server, client->socket, &frame) !=
			ESP_OK) {
			(void)httpd_sess_trigger_close(service_server, client->socket);
			forget(client);
		}
	}
}

bool service_socket_ready(void) {
	return atomic_load(&listeners) > 0 &&
		   (TickType_t)(xTaskGetTickCount() - atomic_load(&flushed)) >=
			   pdMS_TO_TICKS(PERIOD_MS);
}

void service_socket_flush(void) {
	if (!service_socket_ready()) {
		return;
	}
	atomic_store(&flushed, xTaskGetTickCount());
	for (size_t index = 0; index < sizeof(topics) / sizeof(topics[0]);
		 index++) {
		const size_t length = compose(topics[index].name, topics[index].build);
		const uint32_t hash = digest(length);
		if (hash != topics[index].sent) {
			topics[index].sent = hash;
			publish(length, EVERYONE);
		}
	}
	for (size_t index = 0; index < panel_count; index++) {
		unsigned wanted = 0;
		for (size_t slot = 0; slot < SERVICE_STREAMS; slot++) {
			wanted |= clients[slot].panels;
		}
		if ((wanted & (1U << index)) != 0) {
			publish(compose(panels[index].name, panels[index].build),
					(int)index);
		}
	}
}

static esp_err_t reply(httpd_req_t* request, size_t length) {
	httpd_ws_frame_t frame = {.final = true,
							  .type = HTTPD_WS_TYPE_TEXT,
							  .payload = (uint8_t*)message,
							  .len = length};
	return length != 0 ? httpd_ws_send_frame(request, &frame) : ESP_OK;
}

static esp_err_t opened(httpd_req_t* request) {
	Client* client = NULL;
	for (size_t slot = 0; slot < SERVICE_STREAMS && client == NULL; slot++) {
		if (clients[slot].socket == 0) {
			client = &clients[slot];
		}
	}
	if (client == NULL) {
		return ESP_FAIL;
	}
	esp_err_t result = ESP_OK;
	for (size_t index = 0;
		 result == ESP_OK && index < sizeof(topics) / sizeof(topics[0]);
		 index++) {
		result =
			reply(request, compose(topics[index].name, topics[index].build));
	}
	if (result == ESP_OK) {
		result = service_console_attach(request);
	}
	if (result == ESP_OK) {
		*client = (Client){.socket = httpd_req_to_sockfd(request)};
		atomic_fetch_add(&listeners, 1);
	}
	return result;
}

static esp_err_t subscribe(httpd_req_t* request, const char* name, bool on) {
	const int socket = httpd_req_to_sockfd(request);
	for (size_t slot = 0; slot < SERVICE_STREAMS; slot++) {
		Client* client = &clients[slot];
		for (size_t index = 0; client->socket == socket && index < panel_count;
			 index++) {
			if (strcmp(panels[index].name, name) != 0) {
				continue;
			}
			client->panels = on ? client->panels | (1U << index)
								: client->panels & ~(1U << index);
			return on ? reply(request, compose(name, panels[index].build))
					  : ESP_OK;
		}
	}
	return ESP_OK;
}

static esp_err_t received(httpd_req_t* request) {
	char line[LINE] = {0};
	httpd_ws_frame_t frame = {.payload = (uint8_t*)line};
	const esp_err_t result =
		httpd_ws_recv_frame(request, &frame, sizeof(line) - 1);
	if (result != ESP_OK || frame.type != HTTPD_WS_TYPE_TEXT) {
		return result;
	}
	line[strcspn(line, "\r\n")] = '\0';
	if (strncmp(line, "c ", 2) == 0) {
		service_system->console_line(service_system->context, line + 2);
	} else if (strncmp(line, "sub ", 4) == 0) {
		return subscribe(request, line + 4, true);
	} else if (strncmp(line, "unsub ", 6) == 0) {
		return subscribe(request, line + 6, false);
	} else {
		(void)service_input_line(httpd_req_to_sockfd(request), line);
	}
	return ESP_OK;
}

void service_socket_closed(int socket) {
	for (size_t slot = 0; slot < SERVICE_STREAMS; slot++) {
		if (clients[slot].socket == socket) {
			forget(&clients[slot]);
		}
	}
}

esp_err_t service_socket_register(void) {
	return service_register_stream("/api/v1/socket", opened, received);
}
