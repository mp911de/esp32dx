#include <stdarg.h>
#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "internal.h"

enum { HISTORY = 4096, LINE = 256 };

static ServiceClients clients;
static atomic_size_t pending;
static SemaphoreHandle_t lock;
EXT_RAM_BSS_ATTR static char history[HISTORY];
static size_t history_length;

static bool init_console_buffers(void) {
	if (lock == NULL) {
		lock = xSemaphoreCreateMutex();
	}
	return lock != NULL;
}

void service_console_write(const char* text, size_t length) {
	if (!init_console_buffers()) {
		return;
	}
	xSemaphoreTake(lock, portMAX_DELAY);
	if (length >= HISTORY) {
		text += length - HISTORY;
		length = HISTORY;
	}
	if (history_length + length > HISTORY) {
		const size_t drop = history_length + length - HISTORY;
		memmove(history, history + drop, history_length - drop);
		history_length -= drop;
	}
	memcpy(history + history_length, text, length);
	history_length += length;
	const size_t total = atomic_load(&pending) + length;
	atomic_store(&pending, total < HISTORY ? total : HISTORY);
	xSemaphoreGive(lock);
}

void service_console_printf(const char* format, ...) {
	char line[LINE];
	va_list arguments = {0};
	va_start(arguments, format);
	const int length = vsnprintf(line, sizeof(line) - 2, format, arguments);
	va_end(arguments);
	if (length < 0) {
		return;
	}
	const size_t used =
		(size_t)length < sizeof(line) - 2 ? (size_t)length : sizeof(line) - 3;
	line[used] = '\r';
	line[used + 1] = '\n';
	if (fwrite(line, 1, used + 2, stdout) == used + 2) {
		(void)fflush(stdout);
	}
	service_console_write(line, used + 2);
}

bool service_console_ready(void) { return atomic_load(&pending) != 0; }

esp_err_t service_console_attach(httpd_req_t* request) {
	EXT_RAM_BSS_ATTR static char copy[HISTORY];
	xSemaphoreTake(lock, portMAX_DELAY);
	const size_t length = history_length;
	const size_t fresh = atomic_exchange(&pending, 0);
	const size_t start = request != NULL ? 0 : length - fresh;
	memcpy(copy + start, history + start, length - start);
	xSemaphoreGive(lock);
	if (fresh != 0) {
		service_clients_send(&clients, HTTPD_WS_TYPE_BINARY,
							 (const uint8_t*)copy + length - fresh, fresh);
	}
	if (request == NULL) {
		return ESP_OK;
	}
	service_clients_add(&clients, httpd_req_to_sockfd(request));
	httpd_ws_frame_t backlog = {.final = true,
								.type = HTTPD_WS_TYPE_BINARY,
								.payload = (uint8_t*)copy,
								.len = length};
	return length > 0 ? httpd_ws_send_frame(request, &backlog) : ESP_OK;
}

void service_console_flush(void) {
	if (service_console_ready()) {
		(void)service_console_attach(NULL);
	}
}

static esp_err_t stream(httpd_req_t* request) {
	char line[LINE] = {0};
	httpd_ws_frame_t frame = {.payload = (uint8_t*)line};
	const esp_err_t result =
		httpd_ws_recv_frame(request, &frame, sizeof(line) - 1);
	if (result == ESP_OK && frame.type == HTTPD_WS_TYPE_TEXT) {
		line[strcspn(line, "\r\n")] = '\0';
		service_system->console_line(service_system->context, line);
	}
	return result;
}

void service_console_closed(int socket) {
	service_clients_remove(&clients, socket);
}

esp_err_t service_console_register(void) {
	if (!init_console_buffers()) {
		return ESP_ERR_NO_MEM;
	}
	return service_register_stream("/api/v1/console", service_console_attach,
								   stream);
}
