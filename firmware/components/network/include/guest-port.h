#ifndef ESP386DX_GUEST_PORT_H
#define ESP386DX_GUEST_PORT_H

#include <stddef.h>
#include <stdint.h>

enum { BRIDGE_FRAME_MAX = 1514 };

typedef int (*BridgeFrame)(void* context, const uint8_t* frame, size_t size,
						   uint64_t time_us);

typedef struct {
	uint8_t mac[6];
	BridgeFrame send;
	void* link;
	BridgeFrame receive;
	void* guest;
	BridgeFrame capture;
	void* capture_context;
} GuestPort;

void guest_port_derive_mac(const uint8_t base[6], uint8_t mac[6]);
int guest_port_transmit(GuestPort* network, const uint8_t* frame, size_t size,
						uint64_t time_us);
int guest_port_receive(GuestPort* network, const uint8_t* frame, size_t size,
					   uint64_t time_us);

uint32_t guest_port_checksum_add(uint32_t sum, const uint8_t* bytes,
								 size_t size);
uint16_t guest_port_checksum_finish(uint32_t sum);

#endif
