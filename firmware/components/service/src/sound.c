#include <stdatomic.h>

#include "esp_attr.h"
#include "freertos/FreeRTOS.h"
#include "freertos/stream_buffer.h"
#include "internal.h"
#include "psram.h"

enum { BUFFER_BYTES = SERVICE_SOUND_PENDING_BYTES + 1 };

static ServiceClients clients;
static StreamBufferHandle_t pending;
static atomic_bool listening;

void service_sound_write(const int16_t* stereo, size_t frames) {
	const size_t bytes = frames * SERVICE_SOUND_FRAME_BYTES;
	if (atomic_load(&listening) &&
		xStreamBufferSpacesAvailable(pending) >= bytes) {
		xStreamBufferSend(pending, stereo, bytes, 0);
	}
}

bool service_sound_ready(void) {
	return xStreamBufferBytesAvailable(pending) >= SERVICE_SOUND_CHUNK_BYTES;
}

void service_sound_flush(void) {
	EXT_RAM_BSS_ATTR static uint8_t chunk[SERVICE_SOUND_CHUNK_BYTES];
	if (service_sound_ready()) {
		const size_t length =
			xStreamBufferReceive(pending, chunk, sizeof(chunk), 0);
		service_clients_send(&clients, HTTPD_WS_TYPE_BINARY, chunk, length);
		atomic_store(&listening, service_clients_any(&clients));
	}
}

static esp_err_t opened(httpd_req_t* request) {
	service_clients_add(&clients, httpd_req_to_sockfd(request));
	atomic_store(&listening, true);
	return ESP_OK;
}

void service_sound_closed(int socket) {
	service_clients_remove(&clients, socket);
	atomic_store(&listening, service_clients_any(&clients));
}

esp_err_t service_sound_register(void) {
	static StaticStreamBuffer_t control;
	uint8_t* storage = psram_take(PSRAM_SOUND, BUFFER_BYTES);
	pending = storage != NULL ? xStreamBufferCreateStatic(BUFFER_BYTES, 1,
														  storage, &control)
							  : NULL;
	if (pending == NULL) {
		return ESP_ERR_NO_MEM;
	}
	return service_register_stream("/api/v1/sound", opened, NULL);
}
