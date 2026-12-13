#include "pcap.h"

static int write16(FILE* file, uint16_t value) {
	uint8_t bytes[2] = {(uint8_t)value, (uint8_t)(value >> 8)};
	return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes) ? 0 : -1;
}

static int write32(FILE* file, uint32_t value) {
	uint8_t bytes[4] = {(uint8_t)value, (uint8_t)(value >> 8),
						(uint8_t)(value >> 16), (uint8_t)(value >> 24)};
	return fwrite(bytes, 1, sizeof(bytes), file) == sizeof(bytes) ? 0 : -1;
}

int guestnet_pcap_open(GuestNetPcap* capture, const char* path) {
	*capture = (GuestNetPcap){.file = fopen(path, "wb")};
	if (capture->file == NULL) {
		capture->failed = 1;
		return -1;
	}
	capture->failed = write32(capture->file, 0xa1b2c3d4U) ||
					  write16(capture->file, 2) || write16(capture->file, 4) ||
					  write32(capture->file, 0) || write32(capture->file, 0) ||
					  write32(capture->file, GUESTNET_FRAME_MAX) ||
					  write32(capture->file, 1);
	return capture->failed ? -1 : 0;
}

int guestnet_pcap_write(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us) {
	GuestNetPcap* capture = context;
	if (capture->failed || capture->file == NULL || frame == NULL ||
		size < 14 || size > GUESTNET_FRAME_MAX ||
		time_us / 1000000 > UINT32_MAX) {
		capture->failed = 1;
		return -1;
	}
	capture->failed = write32(capture->file, (uint32_t)(time_us / 1000000)) ||
					  write32(capture->file, (uint32_t)(time_us % 1000000)) ||
					  write32(capture->file, (uint32_t)size) ||
					  write32(capture->file, (uint32_t)size) ||
					  fwrite(frame, 1, size, capture->file) != size;
	return capture->failed ? -1 : 0;
}

int guestnet_pcap_close(GuestNetPcap* capture) {
	if (capture->file != NULL) {
		capture->failed |= fclose(capture->file) != 0;
		capture->file = NULL;
	}
	return capture->failed ? -1 : 0;
}
