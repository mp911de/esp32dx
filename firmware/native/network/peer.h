#ifndef ESP386DX_GUESTNET_PEER_H
#define ESP386DX_GUESTNET_PEER_H

#include "guest-port.h"
#include "tcp.h"

enum { GUESTNET_PEER_QUEUE = 16, GUESTNET_PEER_TCP_QUEUE = 8 };

typedef struct {
	uint8_t frame[BRIDGE_FRAME_MAX];
	size_t size;
	uint64_t due_us;
} GuestNetPacket;

typedef struct {
	GuestPort* network;
	GuestNetPacket queue[GUESTNET_PEER_QUEUE];
	size_t first;
	size_t count;
	int silent;
	int no_lease;
	GuestNetTcp* tcp;
} GuestNetPeer;

void guestnet_peer_init(GuestNetPeer* peer, GuestPort* network, int silent);
int guestnet_peer_send(void* context, const uint8_t* frame, size_t size,
					   uint64_t time_us);
void guestnet_peer_serve(GuestNetPeer* peer, GuestNetTcp* tcp, uint16_t port,
						 const GuestNetStream* stream);
int guestnet_peer_step(GuestNetPeer* peer, uint64_t time_us);

#endif
