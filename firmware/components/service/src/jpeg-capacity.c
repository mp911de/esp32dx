#include "jpeg-capacity.h"

size_t service_jpeg_first_capacity(size_t raw, size_t last) {
	size_t payload = last * 2;
	if (payload < raw / SERVICE_JPEG_FIRST_DIVISOR) {
		payload = raw / SERVICE_JPEG_FIRST_DIVISOR;
	}
	return (payload < raw ? payload : raw) + SERVICE_JPEG_HEADER_BYTES;
}

size_t service_jpeg_next_capacity(size_t raw, size_t capacity) {
	const size_t most = raw + SERVICE_JPEG_HEADER_BYTES;
	if (capacity >= most) {
		return 0;
	}
	return capacity * 2 < most ? capacity * 2 : most;
}
