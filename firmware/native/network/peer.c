#include "peer.h"

#include <string.h>

static const uint8_t gateway_mac[6] = {2, 0, 0, 0, 2, 2};
static const uint8_t gateway_ip[4] = {10, 0, 2, 2};
static const uint8_t remote_ip[4] = {1, 1, 1, 1};
static const uint8_t lease_ip[4] = {10, 0, 2, 15};
static const uint8_t zero_ip[4] = {0};
static const uint8_t broadcast_ip[4] = {255, 255, 255, 255};
static const uint8_t broadcast_mac[6] = {255, 255, 255, 255, 255, 255};

typedef struct {
	const uint8_t* bootp;
	const uint8_t* requested;
	const uint8_t* server;
	uint8_t message;
} DhcpRequest;

static uint16_t read16(const uint8_t* bytes) {
	return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static void write16(uint8_t* bytes, uint16_t value) {
	bytes[0] = (uint8_t)(value >> 8);
	bytes[1] = (uint8_t)value;
}

static uint16_t checksum(const uint8_t* bytes, size_t size) {
	return guest_port_checksum_finish(guest_port_checksum_add(0, bytes, size));
}

static uint16_t udp_checksum(const uint8_t* ip, const uint8_t* udp,
							 size_t size) {
	uint32_t sum = (uint16_t)~checksum(ip + 12, 8);
	sum += 17U + (uint32_t)size + (uint16_t)~checksum(udp, size);
	while (sum >> 16) {
		sum = (sum & 0xffffU) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

static int dhcp_options(DhcpRequest* request, const uint8_t* options,
						size_t size) {
	for (size_t offset = 0; offset < size;) {
		uint8_t tag = options[offset++];
		if (tag == 255) {
			return request->message != 0;
		}
		if (tag == 0) {
			continue;
		}
		if (offset == size) {
			return 0;
		}
		size_t length = options[offset++];
		if (length > size - offset) {
			return 0;
		}
		switch (tag) {
			case 53:
				if (length != 1 || request->message != 0 ||
					options[offset] == 0) {
					return 0;
				}
				request->message = options[offset];
				break;
			case 50:
				if (length != 4 || request->requested != NULL) {
					return 0;
				}
				request->requested = options + offset;
				break;
			case 54:
				if (length != 4 || request->server != NULL) {
					return 0;
				}
				request->server = options + offset;
				break;
			default:
				break;
		}
		offset += length;
	}
	return 0;
}

static int dhcp_request(DhcpRequest* request, const uint8_t* frame,
						size_t size) {
	if (size < 14 + 20 + 8 + 240 || (frame[14] >> 4) != 4 ||
		(memcmp(frame, gateway_mac, 6) != 0 &&
		 memcmp(frame, broadcast_mac, 6) != 0)) {
		return 0;
	}
	size_t header_size = (size_t)(frame[14] & 15U) * 4;
	size_t total_size = read16(frame + 16);
	if (header_size < 20 || total_size < header_size + 8 + 240 ||
		total_size > size - 14 || (read16(frame + 20) & 0x3fffU) != 0 ||
		frame[22] == 0 || frame[23] != 17 ||
		(memcmp(frame + 30, gateway_ip, 4) != 0 &&
		 memcmp(frame + 30, broadcast_ip, 4) != 0) ||
		checksum(frame + 14, header_size) != 0) {
		return 0;
	}
	const uint8_t* udp = frame + 14 + header_size;
	size_t udp_size = read16(udp + 4);
	if (read16(udp) != 68 || read16(udp + 2) != 67 || udp_size < 8 + 240 ||
		udp_size > total_size - header_size ||
		(read16(udp + 6) != 0 &&
		 udp_checksum(frame + 14, udp, udp_size) != 0)) {
		return 0;
	}
	const uint8_t* bootp = udp + 8;
	static const uint8_t cookie[4] = {99, 130, 83, 99};
	if (bootp[0] != 1 || bootp[1] != 1 || bootp[2] != 6 || bootp[3] != 0 ||
		memcmp(bootp + 28, frame + 6, 6) != 0 ||
		memcmp(bootp + 24, zero_ip, 4) != 0 ||
		memcmp(bootp + 236, cookie, 4) != 0) {
		return 0;
	}
	*request = (DhcpRequest){.bootp = bootp};
	return dhcp_options(request, bootp + 240, udp_size - 8 - 240);
}

static size_t dhcp_reply(uint8_t* reply, const uint8_t* frame, size_t size) {
	DhcpRequest request;
	if (!dhcp_request(&request, frame, size)) {
		return 0;
	}
	const uint8_t* ciaddr = request.bootp + 12;
	int configured = memcmp(ciaddr, zero_ip, 4) != 0;
	uint8_t message;
	if (request.message == 1 && !configured && request.server == NULL) {
		message = 2;
	} else if (request.message == 3) {
		if ((request.server != NULL &&
			 memcmp(request.server, gateway_ip, 4) != 0) ||
			(configured &&
			 (request.server != NULL || request.requested != NULL)) ||
			(!configured && request.requested == NULL)) {
			return 0;
		}
		const uint8_t* address = configured ? ciaddr : request.requested;
		message = memcmp(address, lease_ip, 4) == 0 ? 5 : 6;
	} else {
		return 0;
	}
	int broadcast =
		message == 6 ||
		(!configured && (read16(request.bootp + 10) & 0x8000U) != 0);
	memcpy(reply, broadcast ? broadcast_mac : frame + 6, 6);
	memcpy(reply + 6, gateway_mac, 6);
	write16(reply + 12, 0x0800);
	reply[14] = 0x45;
	write16(reply + 16, 20 + 8 + 300);
	reply[22] = 64;
	reply[23] = 17;
	memcpy(reply + 26, gateway_ip, 4);
	memcpy(reply + 30,
		   broadcast ? broadcast_ip : (configured ? ciaddr : lease_ip), 4);
	write16(reply + 24, checksum(reply + 14, 20));
	uint8_t* udp = reply + 34;
	write16(udp, 67);
	write16(udp + 2, 68);
	write16(udp + 4, 8 + 300);
	uint8_t* bootp = udp + 8;
	bootp[0] = 2;
	bootp[1] = 1;
	bootp[2] = 6;
	memcpy(bootp + 4, request.bootp + 4, 4);
	memcpy(bootp + 10, request.bootp + 10, 2);
	if (message != 6) {
		memcpy(bootp + 12, ciaddr, 4);
		memcpy(bootp + 16, lease_ip, 4);
	}
	memcpy(bootp + 28, request.bootp + 28, 16);
	memcpy(bootp + 236, request.bootp + 236, 4);
	uint8_t* options = bootp + 240;
	options[0] = 53;
	options[1] = 1;
	options[2] = message;
	options[3] = 54;
	options[4] = 4;
	memcpy(options + 5, gateway_ip, 4);
	if (message == 6) {
		options[9] = 255;
	} else {
		static const uint8_t parameters[] = {
			1, 4,   255, 255, 255, 0, 3, 4,  10, 0, 2, 2, 51, 4,   0,  0,
			0, 120, 58,  4,   0,   0, 0, 60, 59, 4, 0, 0, 0,  105, 255};
		memcpy(options + 9, parameters, sizeof(parameters));
	}
	uint16_t sum = udp_checksum(reply + 14, udp, 8 + 300);
	write16(udp + 6, sum == 0 ? 0xffffU : sum);
	return 14 + 20 + 8 + 300;
}

static size_t arp_reply(uint8_t* reply, const uint8_t* frame, size_t size) {
	static const uint8_t arp_request[8] = {0, 1, 8, 0, 6, 4, 0, 1};
	if (size < 42 || memcmp(frame + 14, arp_request, 8) != 0 ||
		memcmp(frame + 6, frame + 22, 6) != 0 ||
		memcmp(frame + 38, gateway_ip, 4) != 0) {
		return 0;
	}
	memcpy(reply, frame + 6, 6);
	memcpy(reply + 6, gateway_mac, 6);
	write16(reply + 12, 0x0806);
	memcpy(reply + 14, arp_request, 8);
	reply[21] = 2;
	memcpy(reply + 22, gateway_mac, 6);
	memcpy(reply + 28, gateway_ip, 4);
	memcpy(reply + 32, frame + 22, 10);
	return 60;
}

static size_t echo_reply(uint8_t* reply, const uint8_t* frame, size_t size) {
	if (size < 42 || (frame[14] >> 4) != 4 ||
		memcmp(frame, gateway_mac, 6) != 0) {
		return 0;
	}
	size_t header_size = (size_t)(frame[14] & 15U) * 4;
	size_t total_size = read16(frame + 16);
	if (header_size < 20 || total_size < header_size + 8 ||
		total_size > size - 14 || (read16(frame + 20) & 0x3fffU) != 0 ||
		frame[22] <= 1 || frame[23] != 1 ||
		memcmp(frame + 30, remote_ip, 4) != 0 ||
		checksum(frame + 14, header_size) != 0) {
		return 0;
	}
	const uint8_t* icmp = frame + 14 + header_size;
	size_t icmp_size = total_size - header_size;
	if (icmp[0] != 8 || icmp[1] != 0 || checksum(icmp, icmp_size) != 0) {
		return 0;
	}
	memcpy(reply, frame + 6, 6);
	memcpy(reply + 6, gateway_mac, 6);
	write16(reply + 12, 0x0800);
	reply[14] = 0x45;
	write16(reply + 16, (uint16_t)(20 + icmp_size));
	memcpy(reply + 18, frame + 18, 2);
	reply[22] = 63;
	reply[23] = 1;
	memcpy(reply + 26, remote_ip, 4);
	memcpy(reply + 30, frame + 26, 4);
	write16(reply + 24, checksum(reply + 14, 20));
	memcpy(reply + 34, icmp, icmp_size);
	reply[34] = 0;
	write16(reply + 36, 0);
	write16(reply + 36, checksum(reply + 34, icmp_size));
	size_t reply_size = 34 + icmp_size;
	return reply_size < 60 ? 60 : reply_size;
}

void guestnet_peer_init(GuestNetPeer* peer, GuestPort* network, int silent) {
	*peer = (GuestNetPeer){.network = network, .silent = silent};
}

static int enqueue(GuestNetPeer* peer, const uint8_t* frame, size_t size,
				   uint64_t time_us) {
	if (peer->count == GUESTNET_PEER_QUEUE || time_us > UINT64_MAX - 1000) {
		return -1;
	}
	size_t index = (peer->first + peer->count) % GUESTNET_PEER_QUEUE;
	GuestNetPacket* packet = &peer->queue[index];
	memcpy(packet->frame, frame, size);
	packet->size = size;
	packet->due_us = time_us + 1000;
	peer->count++;
	return 0;
}

int guestnet_peer_send(void* context, const uint8_t* frame, size_t size,
					   uint64_t time_us) {
	GuestNetPeer* peer = context;
	if (frame == NULL || size < 14 || size > BRIDGE_FRAME_MAX) {
		return -1;
	}
	if (peer->silent || memcmp(frame + 6, peer->network->mac, 6) != 0) {
		return 0;
	}
	uint8_t reply[BRIDGE_FRAME_MAX] = {0};
	size_t reply_size = 0;
	switch (read16(frame + 12)) {
		case 0x0806:
			reply_size = arp_reply(reply, frame, size);
			break;
		case 0x0800:
			if (size < 14 + 20) {
				break;
			}
			if (frame[23] == 1) {
				reply_size = echo_reply(reply, frame, size);
			} else if (frame[23] == 6 && peer->tcp != NULL) {
				reply_size = guestnet_tcp_receive(peer->tcp, frame, size, reply,
												  time_us);
			} else if (frame[23] == 17 && !peer->no_lease) {
				reply_size = dhcp_reply(reply, frame, size);
			}
			break;
		default:
			break;
	}
	return reply_size == 0 ? 0 : enqueue(peer, reply, reply_size, time_us);
}

void guestnet_peer_serve(GuestNetPeer* peer, GuestNetTcp* tcp, uint16_t port,
						 const GuestNetStream* stream) {
	guestnet_tcp_init(tcp, gateway_ip, gateway_mac, port, stream);
	peer->tcp = tcp;
}

int guestnet_peer_step(GuestNetPeer* peer, uint64_t time_us) {
	while (peer->count != 0 && peer->queue[peer->first].due_us <= time_us) {
		GuestNetPacket* packet = &peer->queue[peer->first];
		if (guest_port_receive(peer->network, packet->frame, packet->size,
							   time_us) < 0) {
			return -1;
		}
		peer->first = (peer->first + 1) % GUESTNET_PEER_QUEUE;
		peer->count--;
	}
	while (peer->tcp != NULL && peer->count < GUESTNET_PEER_TCP_QUEUE) {
		uint8_t frame[BRIDGE_FRAME_MAX];
		size_t size = guestnet_tcp_step(peer->tcp, frame, time_us);
		if (size == 0) {
			break;
		}
		(void)enqueue(peer, frame, size, time_us);
	}
	return 0;
}
