#include <stdlib.h>

#include "driver/jpeg_encode.h"
#include "esp_cache.h"
#include "internal.h"
#include "psram.h"

enum { QUALITY = 80, TIMEOUT_MS = 100 };

static jpeg_encoder_handle_t encoder;
static size_t last_length;
static uint8_t* claimed_output;
static size_t claimed_bytes;

ServiceJpeg service_port_jpeg(const uint16_t* rgb565, int width, int height,
							  uint8_t** jpeg, size_t* length, size_t* needed) {
	const jpeg_encode_engine_cfg_t engine = {.timeout_ms = TIMEOUT_MS};
	if (encoder == NULL) {
		const esp_err_t created = jpeg_new_encoder_engine(&engine, &encoder);
		if (created != ESP_OK) {
			*needed = 0;
			return created == ESP_ERR_NO_MEM ? SERVICE_JPEG_NO_MEMORY
											 : SERVICE_JPEG_FAILED;
		}
	}
	const size_t raw = SERVICE_SCREEN_PICTURE_BYTES(width, height);
	const jpeg_encode_cfg_t picture = {.height = (uint32_t)height,
									   .width = (uint32_t)width,
									   .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
									   .sub_sample = JPEG_DOWN_SAMPLING_YUV420,
									   .image_quality = QUALITY};
	const jpeg_encode_memory_alloc_cfg_t output_memory = {
		.buffer_direction = JPEG_ENC_ALLOC_OUTPUT_BUFFER};
	for (size_t capacity = service_jpeg_first_capacity(raw, last_length);
		 capacity != 0; capacity = service_jpeg_next_capacity(raw, capacity)) {
		size_t allocated = 0;
		uint8_t* output =
			jpeg_alloc_encoder_mem(capacity, &output_memory, &allocated);
		if (output == NULL || !psram_claim(PSRAM_DESKTOP, allocated)) {
			free(output);
			*needed = capacity;
			return SERVICE_JPEG_NO_MEMORY;
		}
		uint32_t written = 0;
		esp_err_t result =
			esp_cache_msync(output, allocated, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
		if (result == ESP_OK) {
			result = jpeg_encoder_process(
				encoder, &picture, (const uint8_t*)rgb565, (uint32_t)raw,
				output, (uint32_t)allocated, &written);
		}
		if (result == ESP_OK) {
			claimed_output = output;
			claimed_bytes = allocated;
			last_length = written;
			*jpeg = output;
			*length = written;
			return SERVICE_JPEG_DONE;
		}
		free(output);
		psram_release(PSRAM_DESKTOP, allocated);
		if (result != ESP_ERR_INVALID_STATE) {
			return SERVICE_JPEG_FAILED;
		}
	}
	return SERVICE_JPEG_FAILED;
}

void service_port_jpeg_free(uint8_t* jpeg) {
	if (jpeg != NULL && jpeg == claimed_output) {
		psram_release(PSRAM_DESKTOP, claimed_bytes);
		claimed_output = NULL;
	}
	free(jpeg);
}
