#ifndef ESP386DX_ETHERNET_H
#define ESP386DX_ETHERNET_H

#include <stdatomic.h>
#include <stdbool.h>

#include "guestnet.h"

enum { ETHERNET_QUEUE = 8, ETHERNET_DEVICE = 1, ETHERNET_GUEST = 2 };

typedef struct {
	uint8_t bytes[GUESTNET_FRAME_MAX];
	size_t size;
	uint64_t time_us;
} EthernetPacket;

typedef struct {
	EthernetPacket packets[ETHERNET_QUEUE];
	atomic_uint head;
	atomic_uint tail;
	atomic_uint dropped;
	atomic_uint failed;
} EthernetQueue;

typedef struct {
	uint8_t device_mac[6];
	uint8_t guest_mac[6];
	EthernetQueue receive;
	EthernetQueue transmit;
	atomic_uint invalid;
	atomic_uint filtered;
} Ethernet;

void ethernet_init(Ethernet* ethernet, const uint8_t base_mac[6]);
unsigned ethernet_wire_receive(Ethernet* ethernet, const uint8_t* frame,
							   size_t size, uint64_t time_us);
int ethernet_guest_send(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us);
unsigned ethernet_guest_step(Ethernet* ethernet, GuestNetFrame receive,
							 void* context);
unsigned ethernet_wire_step(Ethernet* ethernet, GuestNetFrame send,
							void* context);

#endif
