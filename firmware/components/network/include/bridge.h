#ifndef ESP386DX_BRIDGE_H
#define ESP386DX_BRIDGE_H

#include <stdatomic.h>
#include <stdbool.h>

#include "guest-port.h"

enum {
	BRIDGE_QUEUE = 8,
	BRIDGE_DEVICE = 1,
	BRIDGE_GUEST = 2,
	BRIDGE_ANSWER_MAX = 342
};

typedef struct {
	uint8_t bytes[BRIDGE_FRAME_MAX];
	size_t size;
	uint64_t time_us;
} BridgePacket;

typedef struct {
	BridgePacket packets[BRIDGE_QUEUE];
	atomic_uint head;
	atomic_uint tail;
	atomic_uint dropped;
	atomic_uint failed;
} BridgeQueue;

typedef struct {
	uint8_t device_mac[6];
	uint8_t guest_mac[6];
	BridgeQueue receive;
	BridgeQueue transmit;
	struct {
		uint8_t bytes[BRIDGE_ANSWER_MAX];
		size_t size;
	} answer;
	atomic_bool link;
	atomic_uint invalid;
	atomic_uint filtered;
} Bridge;

void bridge_init(Bridge* bridge, const uint8_t base_mac[6]);
unsigned bridge_wire_receive(Bridge* bridge, const uint8_t* frame, size_t size,
							 uint64_t time_us);
int bridge_guest_send(void* context, const uint8_t* frame, size_t size,
					  uint64_t time_us);
unsigned bridge_deliver_to_guest(Bridge* bridge, BridgeFrame receive,
								 void* context);
unsigned bridge_transmit_to_wire(Bridge* bridge, BridgeFrame send,
								 void* context);

#endif
