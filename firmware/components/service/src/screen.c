#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "internal.h"
#include "psram.h"

_Static_assert(SERVICE_SCREEN_PSRAM_BYTES(1, 1) ==
					   2 * SERVICE_SCREEN_PICTURE_BYTES(1, 1) +
						   SERVICE_JPEG_HEADER_BYTES +
						   SERVICE_SCREEN_SLACK_BYTES &&
				   SERVICE_SCREEN_SLACK_BYTES >= PSRAM_HEADER + 64,
			   "the Remote desktop budget counts one picture with its block "
			   "header, one JPEG of raw size with its encoder header and "
			   "cache-line rounding");

enum {
	TAKE_WAIT_MS = 100,
	SPOTS = 16,
	START_BYTES = 2,
	ORIENTATION_BYTE = 31,
	TURN_RIGHT = 6,
	TURN_LEFT = 8
};

static const uint8_t TURNED_START[] = {
	0xFF, 0xD8, 0xFF, 0xE1, 0x00, 0x22, 'E',  'x',  'i',  'f',
	0x00, 0x00, 'M',  'M',  0x00, 0x2A, 0x00, 0x00, 0x00, 0x08,
	0x00, 0x01, 0x01, 0x12, 0x00, 0x03, 0x00, 0x00, 0x00, 0x01,
	0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};

static atomic_size_t held;

static void pack(const ServiceFrame* frame, uint16_t* rgb565) {
	if (frame->rgb565 == NULL) {
		memset(rgb565, 0,
			   SERVICE_SCREEN_PICTURE_BYTES(frame->width, frame->height));
		return;
	}
	for (int y = 0; y < frame->height; y++) {
		memcpy(rgb565 + (size_t)y * frame->width,
			   frame->rgb565 + (size_t)y * frame->stride,
			   frame->width * sizeof(*rgb565));
	}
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

size_t service_screen_bytes(void) { return atomic_load(&held); }

static ServiceFrame as_stored(const ServiceFrame* frame, uint8_t* orientation) {
	*orientation = 0;
	if (abs(frame->across) == 1) {
		return *frame;
	}
	*orientation = frame->across < 0 ? TURN_RIGHT : TURN_LEFT;
	const ptrdiff_t left =
		frame->across < 0 ? (ptrdiff_t)(frame->width - 1) * frame->across : 0;
	const ptrdiff_t top =
		frame->stride < 0 ? (ptrdiff_t)(frame->height - 1) * frame->stride : 0;
	return (ServiceFrame){.rgb565 = frame->rgb565 + left + top,
						  .width = frame->height,
						  .height = frame->width,
						  .stride = abs(frame->across),
						  .across = 1};
}

static bool snapshot(uint8_t** jpeg, size_t* length, uint8_t* orientation) {
	ServiceFrame shown;
	if (!acquire(&shown)) {
		return false;
	}
	const ServiceFrame frame = as_stored(&shown, orientation);
	const int width = frame.width, height = frame.height;
	const size_t bytes = SERVICE_SCREEN_PICTURE_BYTES(width, height);
	uint16_t* copy = NULL;
	if (frame.rgb565 == NULL || frame.stride != width) {
		copy = psram_take(PSRAM_JOB, bytes);
		if (copy != NULL) {
			atomic_store(&held, bytes);
			pack(&frame, copy);
		}
		service_system->frame_release(service_system->context);
		if (copy == NULL) {
			service_console_printf(
				"The %dx%d picture needs %zu bytes of PSRAM, %zu available.",
				width, height, bytes, psram_room(PSRAM_JOB));
			return false;
		}
	}
	size_t needed = 0;
	const ServiceJpeg result =
		service_port_jpeg(copy != NULL ? copy : frame.rgb565, width, height,
						  jpeg, length, &needed);
	if (copy != NULL) {
		psram_give(PSRAM_JOB, copy);
		atomic_store(&held, 0);
	} else {
		service_system->frame_release(service_system->context);
	}
	if (result == SERVICE_JPEG_NO_MEMORY) {
		service_console_printf(
			"The JPEG of the %dx%d picture needs %zu bytes of PSRAM.", width,
			height, needed);
	} else if (result != SERVICE_JPEG_DONE) {
		service_console_printf("The encoder refused the %dx%d picture.", width,
							   height);
	}
	return result == SERVICE_JPEG_DONE;
}

static esp_err_t send_turned(httpd_req_t* request, const uint8_t* jpeg,
							 size_t length, uint8_t orientation) {
	uint8_t start[sizeof(TURNED_START)];
	memcpy(start, TURNED_START, sizeof(start));
	start[ORIENTATION_BYTE] = orientation;
	esp_err_t result =
		httpd_resp_send_chunk(request, (const char*)start, sizeof(start));
	if (result == ESP_OK) {
		result = httpd_resp_send_chunk(request, (const char*)jpeg + START_BYTES,
									   (ssize_t)(length - START_BYTES));
	}
	return result == ESP_OK ? httpd_resp_send_chunk(request, NULL, 0) : result;
}

static esp_err_t capture(httpd_req_t* request) {
	const PsramLoan loan = psram_borrow();
	if (loan != PSRAM_LOAN_GIVEN) {
		return httpd_resp_send_custom_err(
			request,
			loan == PSRAM_LOAN_BUSY ? "409 Conflict"
									: "503 Service Unavailable",
			loan == PSRAM_LOAN_BUSY
				? "A zip or unzip is running. Wait until it is done."
				: "No memory for a screenshot.");
	}
	uint8_t* jpeg = NULL;
	size_t length = 0;
	uint8_t orientation = 0;
	if (!snapshot(&jpeg, &length, &orientation)) {
		psram_return();
		return httpd_resp_send_err(request, HTTPD_500_INTERNAL_SERVER_ERROR,
								   "The screen could not be encoded");
	}
	httpd_resp_set_type(request, "image/jpeg");
	httpd_resp_set_hdr(request, "Cache-Control", "no-store");
	const esp_err_t result =
		orientation == 0
			? httpd_resp_send(request, (const char*)jpeg, (ssize_t)length)
			: send_turned(request, jpeg, length, orientation);
	service_port_jpeg_free(jpeg);
	psram_return();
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
	for (int y = spot[1]; y < spot[1] + spot[3] && frame->rgb565 != NULL; y++) {
		const uint16_t* row = frame->rgb565 + (ptrdiff_t)y * frame->stride;
		for (int x = spot[0]; x < spot[0] + spot[2]; x++) {
			const uint16_t pixel = row[(ptrdiff_t)x * frame->across];
			sum[0] += (pixel >> 11) * 255U / 31U;
			sum[1] += ((pixel >> 5) & 63U) * 255U / 63U;
			sum[2] += (pixel & 31U) * 255U / 31U;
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

esp_err_t service_screen_register(void) {
	static const ServiceRoute routes[] = {
		{"/api/v1/screen.jpg", HTTP_GET, capture},
		{"/api/v1/screen.txt", HTTP_GET, text},
		{"/api/v1/screen/probe", HTTP_GET, probe},
	};
	return service_register_routes(routes, sizeof(routes) / sizeof(routes[0]));
}
