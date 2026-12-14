#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "task-stacks.h"

enum { HISTORY = 4096, PENDING = 4096, CHUNK = 512, LINE = 256 };

static ServiceClients clients;
static StreamBufferHandle_t pending;
static SemaphoreHandle_t lock;
EXT_RAM_BSS_ATTR static char history[HISTORY];
static size_t history_length;

static bool init_console_buffers(void) {
	if (lock == NULL) {
		lock = xSemaphoreCreateMutex();
		pending = xStreamBufferCreate(PENDING, 1);
	}
	return lock != NULL && pending != NULL;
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
	xStreamBufferSend(pending, text, length, 0);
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

static void broadcast_console(void* unused) {
	(void)unused;
	static uint8_t chunk[CHUNK];
	for (;;) {
		const size_t length =
			xStreamBufferReceive(pending, chunk, sizeof(chunk), portMAX_DELAY);
		if (length > 0) {
			service_clients_send(&clients, HTTPD_WS_TYPE_BINARY, chunk, length);
		}
	}
}

static esp_err_t opened(httpd_req_t* request) {
	EXT_RAM_BSS_ATTR static char copy[HISTORY];
	xSemaphoreTake(lock, portMAX_DELAY);
	const size_t length = history_length;
	memcpy(copy, history, length);
	service_clients_add(&clients, httpd_req_to_sockfd(request));
	xSemaphoreGive(lock);
	httpd_ws_frame_t backlog = {.final = true,
								.type = HTTPD_WS_TYPE_BINARY,
								.payload = (uint8_t*)copy,
								.len = length};
	return length > 0 ? httpd_ws_send_frame(request, &backlog) : ESP_OK;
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
	if (!init_console_buffers() ||
		xTaskCreatePinnedToCore(
			broadcast_console, "service console", STACK_SERVICE_CONSOLE, NULL,
			PRIORITY_SERVICE_CONSOLE, NULL, CORE_DEVICES) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	return service_register_stream("/api/v1/console", opened, stream);
}
