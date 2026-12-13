#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "psram.h"

enum {
	FRAME_BYTES = 4,
	CHUNK_BYTES = SERVICE_SOUND_RATE / 25 * FRAME_BYTES,
	PENDING_BYTES = SERVICE_SOUND_PENDING_BYTES
};

_Static_assert(PENDING_BYTES == CHUNK_BYTES * 8,
			   "the pending sound holds eight chunks");

static ServiceClients clients;
static StreamBufferHandle_t pending;

void service_sound_write(const int16_t* stereo, size_t frames) {
	const size_t bytes = frames * FRAME_BYTES;
	if (pending != NULL && service_clients_any(&clients) &&
		xStreamBufferSpacesAvailable(pending) >= bytes) {
		xStreamBufferSend(pending, stereo, bytes, 0);
	}
}

static void pump(void* unused) {
	(void)unused;
	static uint8_t chunk[CHUNK_BYTES];
	for (;;) {
		size_t length = 0;
		while (length < sizeof(chunk)) {
			length += xStreamBufferReceive(
				pending, chunk + length, sizeof(chunk) - length, portMAX_DELAY);
		}
		service_clients_send(&clients, HTTPD_WS_TYPE_BINARY, chunk, length);
	}
}

static esp_err_t opened(httpd_req_t* request) {
	service_clients_add(&clients, httpd_req_to_sockfd(request));
	return ESP_OK;
}

static esp_err_t stream(httpd_req_t* request) {
	httpd_ws_frame_t frame = {0};
	return httpd_ws_recv_frame(request, &frame, 0);
}

void service_sound_closed(int socket) {
	service_clients_remove(&clients, socket);
}

esp_err_t service_sound_register(void) {
	static StaticStreamBuffer_t control;
	uint8_t* storage = psram_take(PSRAM_SOUND, PENDING_BYTES + 1);
	pending = storage != NULL ? xStreamBufferCreateStatic(PENDING_BYTES, 1,
														  storage, &control)
							  : NULL;
	if (pending == NULL ||
		xTaskCreate(pump, "service sound", 4096, NULL, PRIORITY_SERVICE_SOUND,
					NULL) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	return service_register_stream("/api/v1/sound", opened, stream);
}
