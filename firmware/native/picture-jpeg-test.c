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
	size_t most = capacity;
	for (size_t next = service_jpeg_next_capacity(raw, capacity); next != 0;
		 next = service_jpeg_next_capacity(raw, capacity)) {
		require(next > capacity, "a retry did not grow the output");
		capacity = next;
		most = capacity;
		tries++;
	}
	require(most == raw + SERVICE_JPEG_HEADER_BYTES,
			"the last try is not a raw-sized payload plus the header");
	require(tries <= 6, "growth needs more than six tries");
}

int main(void) {
	series(2, 0);
	series(32 * 32 * 2, 0);
	series(720 * 400 * 2, 0);
	series(720 * 400 * 2, 40000);
	series(1024 * 768 * 2, 0);
	series(1024 * 768 * 2, 1024 * 768 * 2);
	printf("picture-jpeg-test: 1x1, 32x32, 720x400 and 1024x768 start with "
		   "header room %d and end at raw plus header; passed\n",
		   SERVICE_JPEG_HEADER_BYTES);
	return 0;
}
