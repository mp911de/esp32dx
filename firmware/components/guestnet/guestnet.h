#ifndef ESP386DX_GUESTNET_H
#define ESP386DX_GUESTNET_H

#include <stddef.h>
#include <stdint.h>

enum { GUESTNET_FRAME_MAX = 1514 };

typedef int (*GuestNetFrame)(void* context, const uint8_t* frame, size_t size,
							 uint64_t time_us);

typedef struct {
	uint8_t mac[6];
	GuestNetFrame send;
	void* link;
	GuestNetFrame receive;
	void* guest;
	GuestNetFrame capture;
	void* capture_context;
} GuestNet;

void guestnet_mac(const uint8_t base[6], uint8_t mac[6]);
int guestnet_transmit(GuestNet* network, const uint8_t* frame, size_t size,
					  uint64_t time_us);
int guestnet_receive(GuestNet* network, const uint8_t* frame, size_t size,
					 uint64_t time_us);

uint32_t guestnet_sum(uint32_t sum, const uint8_t* bytes, size_t size);
uint16_t guestnet_fold(uint32_t sum);

#endif
