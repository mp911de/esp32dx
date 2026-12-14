#include "tcp.h"

#include <string.h>

#include "guest-port.h"

enum {
	FLAG_FIN = 0x01,
	FLAG_SYN = 0x02,
	FLAG_RST = 0x04,
	FLAG_PSH = 0x08,
	FLAG_ACK = 0x10,
	HEADERS = 14 + 20 + 20,
	MSS_DEFAULT = 536,
	MSS_MAX = BRIDGE_FRAME_MAX - HEADERS
};

typedef struct {
	const uint8_t* mac;
	const uint8_t* ip;
	uint16_t port;
	uint16_t destination;
	uint32_t seq;
	uint32_t ack;
	uint16_t window;
	uint8_t flags;
	uint16_t mss;
	const uint8_t* data;
	size_t size;
} Segment;

static uint16_t read16(const uint8_t* bytes) {
	return (uint16_t)((uint16_t)bytes[0] << 8 | bytes[1]);
}

static uint32_t read32(const uint8_t* bytes) {
	return (uint32_t)read16(bytes) << 16 | read16(bytes + 2);
}

static void write16(uint8_t* bytes, uint16_t value) {
	bytes[0] = (uint8_t)(value >> 8);
	bytes[1] = (uint8_t)value;
}

static void write32(uint8_t* bytes, uint32_t value) {
	write16(bytes, (uint16_t)(value >> 16));
	write16(bytes + 2, (uint16_t)value);
}

static uint16_t tcp_checksum(const uint8_t* ip, const uint8_t* tcp,
							 size_t size) {
	uint8_t pseudo[12];
	memcpy(pseudo, ip + 12, 8);
	pseudo[8] = 0;
	pseudo[9] = 6;
	write16(pseudo + 10, (uint16_t)size);
	return guest_port_checksum_finish(
		guest_port_checksum_add(guest_port_checksum_add(0, pseudo, 12), tcp, size));
}

static size_t build(GuestNetTcp* tcp, uint8_t* frame, const Segment* segment) {
	size_t options = segment->mss ? 4 : 0;
	size_t tcp_size = 20 + options + segment->size;
	memcpy(frame, segment->mac, 6);
	memcpy(frame + 6, tcp->mac, 6);
	write16(frame + 12, 0x0800);
	uint8_t* ip = frame + 14;
	memset(ip, 0, 20);
	ip[0] = 0x45;
	write16(ip + 2, (uint16_t)(20 + tcp_size));
	write16(ip + 4, tcp->identification++);
	ip[8] = 64;
	ip[9] = 6;
	memcpy(ip + 12, tcp->ip, 4);
	memcpy(ip + 16, segment->ip, 4);
	write16(ip + 10, guest_port_checksum_finish(guest_port_checksum_add(0, ip, 20)));
	uint8_t* header = ip + 20;
	write16(header, segment->port);
	write16(header + 2, segment->destination);
	write32(header + 4, segment->seq);
	write32(header + 8, segment->ack);
	header[12] = (uint8_t)((20 + options) / 4 << 4);
	header[13] = segment->flags;
	write16(header + 14, segment->window);
	write16(header + 16, 0);
	write16(header + 18, 0);
	if (options) {
		header[20] = 2;
		header[21] = 4;
		write16(header + 22, segment->mss);
	}
	if (segment->size) {
		memcpy(header + 20 + options, segment->data, segment->size);
	}
	write16(header + 16, tcp_checksum(ip, header, tcp_size));
	size_t size = 14 + 20 + tcp_size;
	if (size < 60) {
		memset(frame + size, 0, 60 - size);
		size = 60;
	}
	return size;
}

static size_t send_segment(GuestNetTcp* tcp, GuestNetTcpConnection* c,
						   uint8_t* frame, uint32_t seq, uint8_t flags,
						   const uint8_t* data, size_t size) {
	Segment segment = {.mac = c->guest_mac,
					   .ip = c->guest_ip,
					   .port = tcp->port,
					   .destination = c->guest_port,
					   .seq = seq,
					   .ack = c->rcv_nxt,
					   .window = GUESTNET_TCP_WINDOW,
					   .flags = flags,
					   .mss = (flags & FLAG_SYN) ? MSS_MAX : 0,
					   .data = data,
					   .size = size};
	return build(tcp, frame, &segment);
}

static void release(GuestNetTcp* tcp, GuestNetTcpConnection* c) {
	unsigned slot = (unsigned)(c - tcp->slot);
	c->state = TCP_FREE;
	if (tcp->stream.close) {
		tcp->stream.close(tcp->stream.context, slot);
	}
}

void guestnet_tcp_init(GuestNetTcp* tcp, const uint8_t ip[4],
					   const uint8_t mac[6], uint16_t port,
					   const GuestNetStream* stream) {
	memset(tcp, 0, sizeof(*tcp));
	memcpy(tcp->ip, ip, 4);
	memcpy(tcp->mac, mac, 6);
	tcp->port = port;
	tcp->next_iss = 0x38600000U;
	if (stream) {
		tcp->stream = *stream;
	}
}

static size_t reset(GuestNetTcp* tcp, uint8_t* reply, const uint8_t* frame,
					const uint8_t* header, size_t data_size) {
	uint8_t flags = header[13];
	if (flags & FLAG_RST) {
		return 0;
	}
	Segment segment = {.mac = frame + 6,
					   .ip = frame + 26,
					   .port = read16(header + 2),
					   .destination = read16(header)};
	if (flags & FLAG_ACK) {
		segment.seq = read32(header + 8);
		segment.flags = FLAG_RST;
	} else {
		segment.ack = read32(header + 4) + (uint32_t)data_size +
					  ((flags & FLAG_SYN) ? 1U : 0U) +
					  ((flags & FLAG_FIN) ? 1U : 0U);
		segment.flags = FLAG_RST | FLAG_ACK;
	}
	return build(tcp, reply, &segment);
}

static uint16_t guest_mss(const uint8_t* header, size_t header_size) {
	for (size_t i = 20; i < header_size;) {
		uint8_t kind = header[i];
		if (kind == 0) {
			break;
		}
		if (kind == 1) {
			i++;
			continue;
		}
		if (i + 1 >= header_size || header[i + 1] < 2 ||
			i + header[i + 1] > header_size) {
			break;
		}
		if (kind == 2 && header[i + 1] == 4) {
			uint16_t mss = read16(header + i + 2);
			return mss > MSS_MAX ? MSS_MAX : mss;
		}
		i += header[i + 1];
	}
	return MSS_DEFAULT;
}

static GuestNetTcpConnection* find(GuestNetTcp* tcp, const uint8_t* source,
								   uint16_t port) {
	for (unsigned i = 0; i < GUESTNET_TCP_SLOTS; i++) {
		GuestNetTcpConnection* c = &tcp->slot[i];
		if (c->state != TCP_FREE && c->guest_port == port &&
			memcmp(c->guest_ip, source, 4) == 0) {
			return c;
		}
	}
	return NULL;
}

static size_t accept(GuestNetTcp* tcp, uint8_t* reply, const uint8_t* frame,
					 const uint8_t* header, size_t header_size,
					 uint64_t time_us) {
	GuestNetTcpConnection* c = NULL;
	for (unsigned i = 0; i < GUESTNET_TCP_SLOTS && !c; i++) {
		if (tcp->slot[i].state == TCP_FREE) {
			c = &tcp->slot[i];
		}
	}
	if (!c || !tcp->stream.read || read16(header + 2) != tcp->port ||
		(tcp->stream.open &&
		 tcp->stream.open(tcp->stream.context, (unsigned)(c - tcp->slot)))) {
		return reset(tcp, reply, frame, header, 0);
	}
	memset(c, 0, sizeof(*c));
	c->state = TCP_SYN_RECEIVED;
	memcpy(c->guest_mac, frame + 6, 6);
	memcpy(c->guest_ip, frame + 26, 4);
	c->guest_port = read16(header);
	c->rcv_nxt = read32(header + 4) + 1;
	c->snd_una = tcp->next_iss;
	c->snd_nxt = tcp->next_iss + 1;
	tcp->next_iss += 0x10000U;
	c->snd_wnd = read16(header + 14);
	c->mss = guest_mss(header, header_size);
	c->sent_us = time_us;
	return send_segment(tcp, c, reply, c->snd_una, FLAG_SYN | FLAG_ACK, NULL,
						0);
}

static int acknowledge(GuestNetTcpConnection* c, uint32_t ack) {
	uint32_t acked = ack - c->snd_una;
	if (acked == 0 || acked > c->snd_nxt - c->snd_una) {
		return acked == 0;
	}
	if (c->state == TCP_SYN_RECEIVED) {
		c->state = TCP_OPEN;
		acked--;
		c->snd_una++;
	}
	if (acked > c->pending_size) {
		c->pending_size = 0;
		c->snd_una += acked;
		return 1;
	}
	memmove(c->pending, c->pending + acked, c->pending_size - acked);
	c->pending_size -= acked;
	c->snd_una += acked;
	return 1;
}

size_t guestnet_tcp_receive(GuestNetTcp* tcp, const uint8_t* frame, size_t size,
							uint8_t* reply, uint64_t time_us) {
	if (size < 14 + 20 + 20 || read16(frame + 12) != 0x0800 ||
		(frame[14] >> 4) != 4 || memcmp(frame, tcp->mac, 6) != 0) {
		return 0;
	}
	const uint8_t* ip = frame + 14;
	size_t ip_size = (size_t)(ip[0] & 15U) * 4;
	size_t total = read16(ip + 2);
	if (ip_size < 20 || total < ip_size + 20 || total > size - 14 ||
		(read16(ip + 6) & 0x3fffU) != 0 || ip[9] != 6 ||
		memcmp(ip + 16, tcp->ip, 4) != 0 ||
		guest_port_checksum_finish(guest_port_checksum_add(0, ip, ip_size)) != 0) {
		return 0;
	}
	const uint8_t* header = ip + ip_size;
	size_t tcp_size = total - ip_size;
	size_t header_size = (size_t)(header[12] >> 4) * 4;
	if (header_size < 20 || header_size > tcp_size) {
		return 0;
	}
	if (tcp_checksum(ip, header, tcp_size) != 0) {
		return 0;
	}
	uint8_t flags = header[13];
	uint32_t seq = read32(header + 4);
	const uint8_t* data = header + header_size;
	size_t data_size = tcp_size - header_size;
	GuestNetTcpConnection* c = find(tcp, ip + 12, read16(header));
	if (!c) {
		if ((flags & (FLAG_SYN | FLAG_ACK | FLAG_RST)) == FLAG_SYN) {
			return accept(tcp, reply, frame, header, header_size, time_us);
		}
		return reset(tcp, reply, frame, header, data_size);
	}
	if (flags & FLAG_RST) {
		if (seq == c->rcv_nxt) {
			release(tcp, c);
		}
		return 0;
	}
	if (flags & FLAG_SYN) {
		if (c->state == TCP_SYN_RECEIVED && seq + 1 == c->rcv_nxt) {
			c->sent_us = time_us;
			return send_segment(tcp, c, reply, c->snd_una, FLAG_SYN | FLAG_ACK,
								NULL, 0);
		}
		return send_segment(tcp, c, reply, c->snd_nxt, FLAG_ACK, NULL, 0);
	}
	if (!(flags & FLAG_ACK)) {
		return 0;
	}
	if (!acknowledge(c, read32(header + 8))) {
		return send_segment(tcp, c, reply, c->snd_nxt, FLAG_ACK, NULL, 0);
	}
	c->snd_wnd = read16(header + 14);
	c->sent_us = time_us;
	uint32_t offset = c->rcv_nxt - seq;
	int respond = data_size != 0 || (flags & FLAG_FIN);
	if (c->state == TCP_OPEN && offset <= data_size && !c->fin_received) {
		size_t fresh = data_size - offset;
		if (fresh &&
			tcp->stream.write(tcp->stream.context, (unsigned)(c - tcp->slot),
							  data + offset, fresh)) {
			size_t length = send_segment(tcp, c, reply, c->snd_nxt,
										 FLAG_RST | FLAG_ACK, NULL, 0);
			release(tcp, c);
			return length;
		}
		c->rcv_nxt += (uint32_t)fresh;
		if (flags & FLAG_FIN) {
			c->rcv_nxt++;
			c->fin_received = 1;
			(void)tcp->stream.write(tcp->stream.context,
									(unsigned)(c - tcp->slot), NULL, 0);
		}
	}
	size_t length =
		respond ? send_segment(tcp, c, reply, c->snd_nxt, FLAG_ACK, NULL, 0)
				: 0;
	if (c->fin_received && c->fin_sent && c->snd_una == c->snd_nxt) {
		release(tcp, c);
	}
	return length;
}

static size_t step(GuestNetTcp* tcp, GuestNetTcpConnection* c, uint8_t* frame,
				   uint64_t time_us) {
	if (c->snd_una != c->snd_nxt &&
		time_us - c->sent_us >= GUESTNET_TCP_RETRANSMIT_US) {
		c->sent_us = time_us;
		if (c->state == TCP_SYN_RECEIVED) {
			return send_segment(tcp, c, frame, c->snd_una, FLAG_SYN | FLAG_ACK,
								NULL, 0);
		}
		c->snd_nxt = c->snd_una;
		c->fin_sent = 0;
	}
	if (c->state != TCP_OPEN) {
		return 0;
	}
	if (!c->service_done && c->pending_size < GUESTNET_TCP_BUFFER) {
		long got =
			tcp->stream.read(tcp->stream.context, (unsigned)(c - tcp->slot),
							 c->pending + c->pending_size,
							 GUESTNET_TCP_BUFFER - c->pending_size, time_us);
		if (got == GUESTNET_STREAM_ABORT) {
			size_t size = send_segment(tcp, c, frame, c->snd_nxt,
									   FLAG_RST | FLAG_ACK, NULL, 0);
			release(tcp, c);
			return size;
		}
		if (got < 0) {
			c->service_done = 1;
		} else {
			c->pending_size += (size_t)got;
		}
	}
	size_t sent = c->snd_nxt - c->snd_una;
	if (sent > c->pending_size) {
		return 0;
	}
	if (sent < c->pending_size && sent < c->snd_wnd) {
		size_t size = c->pending_size - sent;
		size_t room = c->snd_wnd - sent;
		size = size > c->mss ? c->mss : size;
		size = size > room ? room : size;
		if (c->snd_una == c->snd_nxt) {
			c->sent_us = time_us;
		}
		uint32_t seq = c->snd_nxt;
		c->snd_nxt += (uint32_t)size;
		return send_segment(tcp, c, frame, seq, FLAG_ACK | FLAG_PSH,
							c->pending + sent, size);
	}
	if (c->service_done && sent == c->pending_size && !c->fin_sent) {
		if (c->snd_una == c->snd_nxt) {
			c->sent_us = time_us;
		}
		c->fin_sent = 1;
		uint32_t seq = c->snd_nxt;
		c->snd_nxt++;
		return send_segment(tcp, c, frame, seq, FLAG_FIN | FLAG_ACK, NULL, 0);
	}
	return 0;
}

size_t guestnet_tcp_step(GuestNetTcp* tcp, uint8_t* frame, uint64_t time_us) {
	for (unsigned i = 0; i < GUESTNET_TCP_SLOTS; i++) {
		if (tcp->slot[i].state != TCP_FREE) {
			size_t size = step(tcp, &tcp->slot[i], frame, time_us);
			if (size) {
				return size;
			}
		}
	}
	return 0;
}
