#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "psram.h"
#include "task-stacks.h"

_Static_assert(SERVICE_SCREEN_PSRAM_BYTES(1, 1) ==
					   2 * SERVICE_SCREEN_PICTURE_BYTES(1, 1) +
						   SERVICE_JPEG_HEADER_BYTES +
						   SERVICE_SCREEN_SLACK_BYTES &&
				   SERVICE_SCREEN_SLACK_BYTES >= PSRAM_HEADER + 64,
			   "the Remote desktop budget counts one picture with its block "
			   "header, one JPEG of raw size with its encoder header and "
			   "cache-line rounding");

enum { STREAM_INTERVAL_MS = 100, TAKE_WAIT_MS = 100, SPOTS = 16 };

typedef struct {
	uint16_t* rgb565;
	size_t bytes;
	int width;
	int height;
} Desktop;

typedef struct {
	uint8_t* jpeg;
	size_t length;
	int senders;
} Latest;

static ServiceClients clients;
static SemaphoreHandle_t lock;
static Desktop desktop;
static Latest latest;
static atomic_size_t held;
static bool refused;

static void free_rgb_buffer(void) {
	psram_give(PSRAM_DESKTOP, desktop.rgb565);
	desktop = (Desktop){0};
	atomic_store(&held, 0);
}

static void drop_latest(void) {
	service_port_jpeg_free(latest.jpeg);
	latest = (Latest){0};
}

static void close_when_unwatched(void) {
	if (latest.senders == 0 && !service_clients_any(&clients)) {
		drop_latest();
		free_rgb_buffer();
		refused = false;
	}
}

static bool refuse(const char* sentence, int width, int height, size_t bytes) {
	if (!refused) {
		service_console_printf(sentence, width, height, bytes,
							   psram_room(PSRAM_DESKTOP));
	}
	refused = true;
	free_rgb_buffer();
	return false;
}

static void convert(const ServiceFrame* frame) {
	if (frame->xrgb8888 == NULL) {
		memset(desktop.rgb565, 0, desktop.bytes);
		return;
	}
	for (int y = 0; y < frame->height; y++) {
		const uint32_t* row = frame->xrgb8888 + (size_t)y * frame->stride;
		uint16_t* out = desktop.rgb565 + (size_t)y * frame->width;
		for (int x = 0; x < frame->width; x++) {
			const uint32_t pixel = row[x];
			out[x] =
				(uint16_t)(((pixel >> 8) & 0xF800U) | ((pixel >> 5) & 0x07E0U) |
						   ((pixel >> 3) & 0x001FU));
		}
	}
}

static bool ensure_rgb_buffer(const ServiceFrame* frame) {
	const size_t bytes =
		SERVICE_SCREEN_PICTURE_BYTES(frame->width, frame->height);
	if (bytes == desktop.bytes) {
		return true;
	}
	free_rgb_buffer();
	desktop.rgb565 = psram_take(PSRAM_DESKTOP, bytes);
	if (desktop.rgb565 == NULL) {
		return refuse(
			"Remote desktop off: the %dx%d picture needs %zu bytes of PSRAM "
			"and its budget beside the Guest has %zu left.",
			frame->width, frame->height, bytes);
	}
	desktop.bytes = bytes;
	return true;
}

static bool acquire(ServiceFrame* frame) {
	const TickType_t started = xTaskGetTickCount();
	while (!service_system->frame_acquire(service_system->context, frame)) {
		if (xTaskGetTickCount() - started > pdMS_TO_TICKS(TAKE_WAIT_MS)) {
			return false;
		}
		vTaskDelay(1);
	}
	return true;
}

static bool capture_frame(void) {
	ServiceFrame frame;
	if (!acquire(&frame)) {
		return false;
	}
	const bool taken = ensure_rgb_buffer(&frame);
	if (taken) {
		convert(&frame);
		desktop.width = frame.width;
		desktop.height = frame.height;
	}
	service_system->frame_release(service_system->context);
	return taken;
}

static bool encode(void) {
	size_t needed = 0;
	switch (service_port_jpeg(desktop.rgb565, desktop.width, desktop.height,
							  &latest.jpeg, &latest.length, &needed)) {
		case SERVICE_JPEG_DONE:
			if (refused) {
				service_console_printf("Remote desktop on.");
			}
			refused = false;
			atomic_store(&held, desktop.bytes);
			return true;
		case SERVICE_JPEG_NO_MEMORY:
			return refuse(
				"Remote desktop off: the JPEG of the %dx%d picture needs %zu "
				"bytes of PSRAM and its budget beside the Guest has %zu left.",
				desktop.width, desktop.height, needed);
		default:
			return refuse(
				"Remote desktop off: the encoder refused the %dx%d picture "
				"(%zu bytes, %zu left in its budget).",
				desktop.width, desktop.height, desktop.bytes);
	}
}

static bool acquire_jpeg(bool share_while_sent, const uint8_t** jpeg,
						 size_t* length) {
	xSemaphoreTake(lock, portMAX_DELAY);
	bool lent = share_while_sent;
	if (latest.senders == 0) {
		drop_latest();
		lent = capture_frame() && encode();
	}
	if (lent) {
		latest.senders++;
		*jpeg = latest.jpeg;
		*length = latest.length;
	} else {
		close_when_unwatched();
	}
	xSemaphoreGive(lock);
	return lent;
}

static void release_jpeg(void) {
	xSemaphoreTake(lock, portMAX_DELAY);
	latest.senders--;
	close_when_unwatched();
	xSemaphoreGive(lock);
}

size_t service_screen_bytes(void) { return atomic_load(&held); }

static esp_err_t capture(httpd_req_t* request) {
	const uint8_t* jpeg = NULL;
	size_t length = 0;
	if (!acquire_jpeg(true, &jpeg, &length)) {
		return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
								   "The screen could not be encoded");
	}
	httpd_resp_set_type(request, "image/jpeg");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	const esp_err_t result =
		httpd_resp_send(request, (const char*)jpeg, (ssize_t)length);
	release_jpeg();
	return result;
}

typedef struct {
	httpd_req_t* request;
	bool started;
} TextReply;

static bool send_text(void* context, const char* data, size_t length) {
	TextReply* reply = context;
	reply->started = true;
	return httpd_resp_send_chunk(reply->request, data, (ssize_t)length) ==
		   ESP_OK;
}

static esp_err_t text(httpd_req_t* request) {
	TextReply reply = {.request = request};
	httpd_resp_set_type(request, "text/plain; charset=utf-8");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	if (!service_system->text(service_system->context, send_text, &reply)) {
		if (reply.started) {
			return ESP_FAIL;
		}
		httpd_resp_set_status(request, "503 Service Unavailable");
		return httpd_resp_send(request, "The screen text could not be read.",
							   HTTPD_RESP_USE_STRLEN);
	}
	return httpd_resp_send_chunk(request, NULL, 0);
}

static size_t parse_spots(const char* text, int (*spots)[4]) {
	size_t count = 0;
	int field = 0;
	while (*text != '\0') {
		char* end = NULL;
		const long value = strtol(text, &end, 10);
		if (end == text || value < 0 || value > INT16_MAX ||
			(*end != '\0' && *end != ',') || count == SPOTS) {
			return 0;
		}
		spots[count][field] = (int)value;
		field = (field + 1) % 4;
		count += field == 0 ? 1U : 0U;
		text = *end == ',' ? end + 1 : end;
	}
	return field == 0 ? count : 0;
}

static void mean(const ServiceFrame* frame, const int* spot, unsigned* rgb) {
	uint64_t sum[3] = {0};
	for (int y = spot[1]; y < spot[1] + spot[3] && frame->xrgb8888 != NULL;
		 y++) {
		const uint32_t* row = frame->xrgb8888 + (size_t)y * frame->stride;
		for (int x = spot[0]; x < spot[0] + spot[2]; x++) {
			sum[0] += (row[x] >> 16) & 0xFFU;
			sum[1] += (row[x] >> 8) & 0xFFU;
			sum[2] += row[x] & 0xFFU;
		}
	}
	const uint64_t pixels = (uint64_t)spot[2] * (uint64_t)spot[3];
	for (int channel = 0; channel < 3; channel++) {
		rgb[channel] = (unsigned)((sum[channel] + pixels / 2) / pixels);
	}
}

static esp_err_t probe(httpd_req_t* request) {
	char text[SERVICE_QUERY];
	int spots[SPOTS][4];
	const size_t count =
		service_query_text(request, "spots", text, sizeof(text))
			? parse_spots(text, spots)
			: 0;
	if (count == 0) {
		return httpd_resp_send_err(
			request, HTTPD_400_BAD_REQUEST,
			"spots=X,Y,W,H,... names up to 16 areas of the picture");
	}
	ServiceFrame frame;
	if (!acquire(&frame)) {
		return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
								   "The picture could not be read");
	}
	char json[64 + SPOTS * 16];
	int used =
		snprintf(json, sizeof(json), "{\"width\":%d,\"height\":%d,\"spots\":[",
				 frame.width, frame.height);
	bool inside = true;
	for (size_t index = 0; index < count && inside; index++) {
		const int* spot = spots[index];
		inside = spot[2] > 0 && spot[3] > 0 &&
				 spot[0] + spot[2] <= frame.width &&
				 spot[1] + spot[3] <= frame.height;
		unsigned rgb[3] = {0};
		if (inside) {
			mean(&frame, spot, rgb);
		}
		used +=
			snprintf(json + used, sizeof(json) - (size_t)used, "%s[%u,%u,%u]",
					 index == 0 ? "" : ",", rgb[0], rgb[1], rgb[2]);
	}
	service_system->frame_release(service_system->context);
	if (!inside) {
		return httpd_resp_send_err(request, HTTPD_400_BAD_REQUEST,
								   "A spot lies outside the picture");
	}
	(void)snprintf(json + used, sizeof(json) - (size_t)used, "]}");
	return service_reply_json(request, json);
}

static void stream_screen(void* unused) {
	(void)unused;
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(STREAM_INTERVAL_MS));
		if (!service_clients_any(&clients)) {
			if (atomic_load(&held) != 0) {
				xSemaphoreTake(lock, portMAX_DELAY);
				close_when_unwatched();
				xSemaphoreGive(lock);
			}
			continue;
		}
		const uint8_t* jpeg = NULL;
		size_t length = 0;
		if (acquire_jpeg(false, &jpeg, &length)) {
			service_clients_send(&clients, HTTPD_WS_TYPE_BINARY, jpeg, length);
			release_jpeg();
		}
	}
}

static esp_err_t opened(httpd_req_t* request) {
	service_clients_add(&clients, httpd_req_to_sockfd(request));
	return ESP_OK;
}

void service_screen_closed(int socket) {
	service_clients_remove(&clients, socket);
}

esp_err_t service_screen_register(void) {
	lock = xSemaphoreCreateMutex();
	if (lock == NULL || xTaskCreatePinnedToCore(stream_screen, "service screen",
												STACK_SERVICE_SCREEN, NULL,
												PRIORITY_SERVICE_SCREEN, NULL,
												CORE_DEVICES) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	esp_err_t result =
		service_register("/api/v1/screen.jpg", HTTP_GET, capture);
	if (result == ESP_OK) {
		result = service_register("/api/v1/screen.txt", HTTP_GET, text);
	}
	if (result == ESP_OK) {
		result = service_register("/api/v1/screen/probe", HTTP_GET, probe);
	}
	if (result == ESP_OK) {
		result = service_register_stream("/api/v1/screen", opened, NULL);
	}
	return result;
}
