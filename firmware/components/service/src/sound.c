#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "freertos/task.h"
#include "internal.h"
#include "priority.h"
#include "psram.h"
#include "task-stacks.h"

enum { BUFFER_BYTES = SERVICE_SOUND_PENDING_BYTES + 1 };

static ServiceClients clients;
static StreamBufferHandle_t pending;

void service_sound_write(const int16_t* stereo, size_t frames) {
	const size_t bytes = frames * SERVICE_SOUND_FRAME_BYTES;
	if (pending != NULL && service_clients_any(&clients) &&
		xStreamBufferSpacesAvailable(pending) >= bytes) {
		xStreamBufferSend(pending, stereo, bytes, 0);
	}
}

static void stream_audio(void* unused) {
	(void)unused;
	EXT_RAM_BSS_ATTR static uint8_t chunk[SERVICE_SOUND_CHUNK_BYTES];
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

void service_sound_closed(int socket) {
	service_clients_remove(&clients, socket);
}

esp_err_t service_sound_register(void) {
	static StaticStreamBuffer_t control;
	uint8_t* storage = psram_take(PSRAM_SOUND, BUFFER_BYTES);
	pending = storage != NULL ? xStreamBufferCreateStatic(BUFFER_BYTES, 1,
														  storage, &control)
							  : NULL;
	if (pending == NULL ||
		xTaskCreatePinnedToCore(
			stream_audio, "service sound", STACK_SERVICE_SOUND, NULL,
			PRIORITY_SERVICE_SOUND, NULL, CORE_DEVICES) != pdPASS) {
		return ESP_ERR_NO_MEM;
	}
	return service_register_stream("/api/v1/sound", opened, NULL);
}
