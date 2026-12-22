#include <stdlib.h>

#include "driver/jpeg_encode.h"
#include "esp_cache.h"
#include "internal.h"
#include "psram.h"
#include "sdkconfig.h"

enum { QUALITY = 95, TIMEOUT_MS = 100, LINE = CONFIG_CACHE_L2_CACHE_LINE_SIZE };

static jpeg_encoder_handle_t encoder;
static size_t last_length;
static void* output_block;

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
	const size_t room = psram_room(PSRAM_JOB);
	const size_t limit = service_jpeg_payload_limit(
		raw, room > 2 * LINE ? room - room % LINE - 2 * LINE : 0);
	if (limit == 0) {
		*needed = service_jpeg_first_capacity(raw, 0);
		return SERVICE_JPEG_NO_MEMORY;
	}
	const jpeg_encode_cfg_t picture = {.height = (uint32_t)height,
									   .width = (uint32_t)width,
									   .src_type = JPEG_ENCODE_IN_FORMAT_RGB565,
									   .sub_sample = JPEG_DOWN_SAMPLING_YUV444,
									   .image_quality = QUALITY};
	for (size_t capacity = service_jpeg_first_capacity(limit, last_length);
		 capacity != 0;
		 capacity = service_jpeg_next_capacity(limit, capacity)) {
		const size_t allocated = (capacity + LINE - 1) / LINE * LINE;
		uint8_t* block = psram_take(PSRAM_JOB, allocated + LINE);
		if (block == NULL) {
			*needed = capacity;
			return SERVICE_JPEG_NO_MEMORY;
		}
		uint8_t* output = block + -(uintptr_t)block % LINE;
		uint32_t written = 0;
		esp_err_t result =
			esp_cache_msync(output, allocated, ESP_CACHE_MSYNC_FLAG_DIR_M2C);
		if (result == ESP_OK) {
			result = jpeg_encoder_process(
				encoder, &picture, (const uint8_t*)rgb565, (uint32_t)raw,
				output, (uint32_t)allocated, &written);
		}
		if (result == ESP_OK) {
			output_block = block;
			last_length = written;
			*jpeg = output;
			*length = written;
			return SERVICE_JPEG_DONE;
		}
		psram_give(PSRAM_JOB, block);
		if (result != ESP_ERR_INVALID_STATE) {
			return SERVICE_JPEG_FAILED;
		}
	}
	if (limit < raw) {
		*needed = raw + SERVICE_JPEG_HEADER_BYTES;
		return SERVICE_JPEG_NO_MEMORY;
	}
	return SERVICE_JPEG_FAILED;
}

void service_port_jpeg_free(uint8_t* jpeg) {
	(void)jpeg;
	psram_give(PSRAM_JOB, output_block);
	output_block = NULL;
}
