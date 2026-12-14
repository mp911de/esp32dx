#include "guest-port.h"

#include <string.h>

void guest_port_derive_mac(const uint8_t base[6], uint8_t mac[6]) {
	memmove(mac, base, 6);
	uint8_t first = mac[0];
	mac[0] = (uint8_t)((first | 2U) & 0xfeU);
	if (mac[0] == first) {
		mac[5] ^= 1U;
	}
}

static int deliver_frame(GuestPort* network, BridgeFrame deliver, void* context,
						 const uint8_t* frame, size_t size, uint64_t time_us) {
	if (frame == NULL || size < 14 || size > BRIDGE_FRAME_MAX ||
		deliver == NULL) {
		return -1;
	}
	if (network->capture != NULL &&
		network->capture(network->capture_context, frame, size, time_us) != 0) {
		return -1;
	}
	return deliver(context, frame, size, time_us);
}

int guest_port_transmit(GuestPort* network, const uint8_t* frame, size_t size,
						uint64_t time_us) {
	return deliver_frame(network, network->send, network->link, frame, size,
						 time_us);
}

int guest_port_receive(GuestPort* network, const uint8_t* frame, size_t size,
					   uint64_t time_us) {
	return deliver_frame(network, network->receive, network->guest, frame, size,
						 time_us);
}

uint32_t guest_port_checksum_add(uint32_t sum, const uint8_t* bytes,
								 size_t size) {
	for (size_t i = 0; i + 1 < size; i += 2) {
		sum += (uint32_t)bytes[i] << 8 | bytes[i + 1];
	}
	if (size & 1U) {
		sum += (uint32_t)bytes[size - 1] << 8;
	}
	return sum;
}

uint16_t guest_port_checksum_finish(uint32_t sum) {
	while (sum >> 16) {
		sum = (sum & 0xffffU) + (sum >> 16);
	}
	return (uint16_t)~sum;
}
