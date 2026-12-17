#include <stdio.h>
#include <stdlib.h>

#include "jpeg-capacity.h"

enum { IDF_HEADER_BYTES = 640 };

static void require(int condition, const char* message) {
	if (!condition) {
		fprintf(stderr, "FAIL jpeg capacity: %s\n", message);
		exit(1);
	}
}

static void series(size_t raw, size_t last) {
	size_t capacity = service_jpeg_first_capacity(raw, last);
	require(capacity > IDF_HEADER_BYTES,
			"the first output has no room for the encoder header");
	size_t tries = 1;
	for (size_t next = service_jpeg_next_capacity(raw, capacity); next != 0;
		 next = service_jpeg_next_capacity(raw, capacity)) {
		require(next > capacity, "a retry did not grow the output");
		capacity = next;
		tries++;
	}
	require(capacity == raw + SERVICE_JPEG_HEADER_BYTES,
			"the last try is not a raw-sized payload plus the header");
	require(tries <= 6, "growth needs more than six tries");
}

int main(void) {
	const size_t raw = 800 * 600 * 2;
	const size_t room = 512 * 1024;
	const size_t limit = service_jpeg_payload_limit(raw, room);
	require(service_jpeg_first_capacity(limit, raw) == room,
			"previous JPEG exceeds the space beside the selected display");
	require(service_jpeg_payload_limit(raw, SERVICE_JPEG_HEADER_BYTES) == 0,
			"header alone leaves no space for image data");
	require(service_jpeg_payload_limit(raw, raw * 2) == raw,
			"surplus memory grew the JPEG beyond the raw picture");
	series(limit, 0);
	series(2, 0);
	series(32 * 32 * 2, 0);
	series(720 * 400 * 2, 0);
	series(720 * 400 * 2, 40000);
	series(1024 * 768 * 2, 0);
	series(1024 * 768 * 2, 1024 * 768 * 2);
	printf(
		"picture-jpeg-test: 1x1, 32x32, 720x400 and 1024x768 start with "
		"header room %d and end at raw plus header; passed\n",
		SERVICE_JPEG_HEADER_BYTES);
	return 0;
}
