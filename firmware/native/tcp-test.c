#include "tcp.h"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

#include "forward.h"
#include "guestnet.h"
#include "peer.h"

enum { FIN = 1, SYN = 2, RST = 4, PSH = 8, ACK = 16, GUEST_PORT = 1031 };

static const uint8_t gateway_mac[6] = {2, 0, 0, 0, 2, 2};
static const uint8_t gateway_ip[4] = {10, 0, 2, 2};
static const uint8_t guest_mac[6] = {2, 1, 2, 3, 4, 5};
static const uint8_t guest_ip[4] = {10, 0, 2, 15};

static int failures;
static uint16_t syn_mss = 1460;

#define CHECK(condition)                                               \
	do {                                                               \
		if (!(condition)) {                                            \
			printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition); \
			failures++;                                                \
		}                                                              \
	} while (0)

typedef struct {
	uint8_t received[4096];
	size_t received_size;
	int finished;
	int closed;
	int refuse;
	int abort;
	const char* reply;
	size_t offset;
	int end;
} Service;

typedef struct {
	uint8_t flags;
	uint32_t seq;
	uint32_t ack;
	uint16_t window;
	uint16_t source;
	uint16_t destination;
	uint16_t mss;
	size_t data_size;
	const uint8_t* data;
	int valid;
} Parsed;

static uint16_t get16(const uint8_t* bytes) {
	return (uint16_t)(bytes[0] << 8 | bytes[1]);
}

static uint32_t get32(const uint8_t* bytes) {
	return (uint32_t)get16(bytes) << 16 | get16(bytes + 2);
}

static void put16(uint8_t* bytes, unsigned value) {
	bytes[0] = (uint8_t)(value >> 8);
	bytes[1] = (uint8_t)value;
}

static void put32(uint8_t* bytes, uint32_t value) {
	put16(bytes, value >> 16);
	put16(bytes + 2, value & 0xffffU);
}

static uint16_t tcp_sum(const uint8_t* ip, const uint8_t* tcp, size_t size) {
	uint8_t pseudo[12] = {0};
	memcpy(pseudo, ip + 12, 8);
	pseudo[9] = 6;
	put16(pseudo + 10, (unsigned)size);
	return guestnet_fold(guestnet_sum(guestnet_sum(0, pseudo, 12), tcp, size));
}

static size_t segment(uint8_t* frame, uint8_t flags, uint32_t seq, uint32_t ack,
					  uint16_t window, uint16_t port, const char* data) {
	size_t size = data ? strlen(data) : 0;
	size_t options = (flags & SYN) && syn_mss ? 4 : 0;
	memset(frame, 0, 60);
	memcpy(frame, gateway_mac, 6);
	memcpy(frame + 6, guest_mac, 6);
	put16(frame + 12, 0x0800);
	uint8_t* ip = frame + 14;
	ip[0] = 0x45;
	put16(ip + 2, (unsigned)(40 + options + size));
	put16(ip + 6, 0x4000);
	ip[8] = 32;
	ip[9] = 6;
	memcpy(ip + 12, guest_ip, 4);
	memcpy(ip + 16, gateway_ip, 4);
	put16(ip + 10, guestnet_fold(guestnet_sum(0, ip, 20)));
	uint8_t* tcp = ip + 20;
	put16(tcp, GUEST_PORT);
	put16(tcp + 2, port);
	put32(tcp + 4, seq);
	put32(tcp + 8, ack);
	tcp[12] = (uint8_t)((20 + options) / 4 << 4);
	tcp[13] = flags;
	put16(tcp + 14, window);
	if (options) {
		tcp[20] = 2;
		tcp[21] = 4;
		put16(tcp + 22, syn_mss);
	}
	memcpy(tcp + 20 + options, data ? data : "", size);
	put16(tcp + 16, tcp_sum(ip, tcp, 20 + options + size));
	size_t total = 14 + 40 + options + size;
	return total < 60 ? 60 : total;
}

static Parsed parse(const uint8_t* frame, size_t size) {
	Parsed p = {0};
	const uint8_t* ip = frame + 14;
	size_t total = get16(ip + 2);
	const uint8_t* tcp = ip + 20;
	size_t header = (size_t)(tcp[12] >> 4) * 4;
	p.valid = size >= 60 && memcmp(frame, guest_mac, 6) == 0 &&
			  memcmp(frame + 6, gateway_mac, 6) == 0 &&
			  get16(frame + 12) == 0x0800 && ip[0] == 0x45 && ip[9] == 6 &&
			  total + 14 <= size && memcmp(ip + 12, gateway_ip, 4) == 0 &&
			  memcmp(ip + 16, guest_ip, 4) == 0 &&
			  guestnet_fold(guestnet_sum(0, ip, 20)) == 0 &&
			  tcp_sum(ip, tcp, total - 20) == 0;
	p.source = get16(tcp);
	p.destination = get16(tcp + 2);
	p.seq = get32(tcp + 4);
	p.ack = get32(tcp + 8);
	p.flags = tcp[13];
	p.window = get16(tcp + 14);
	if (header == 24 && tcp[20] == 2 && tcp[21] == 4) {
		p.mss = get16(tcp + 22);
	}
	p.data = tcp + header;
	p.data_size = total - 20 - header;
	return p;
}

static int open_service(void* context, unsigned slot) {
	Service* service = context;
	(void)slot;
	return service->refuse ? -1 : 0;
}

static int write_service(void* context, unsigned slot, const uint8_t* data,
						 size_t size) {
	Service* service = context;
	(void)slot;
	if (size == 0) {
		service->finished = 1;
		return 0;
	}
	memcpy(service->received + service->received_size, data, size);
	service->received_size += size;
	return 0;
}

static long read_service(void* context, unsigned slot, uint8_t* data,
						 size_t size, uint64_t time_us) {
	Service* service = context;
	(void)slot;
	(void)time_us;
	if (service->abort) {
		return GUESTNET_STREAM_ABORT;
	}
	if (!service->reply) {
		return 0;
	}
	size_t left = strlen(service->reply) - service->offset;
	if (left == 0) {
		return service->end ? GUESTNET_STREAM_END : 0;
	}
	left = left > size ? size : left;
	memcpy(data, service->reply + service->offset, left);
	service->offset += left;
	return (long)left;
}

static void close_service(void* context, unsigned slot) {
	Service* service = context;
	(void)slot;
	service->closed++;
}

static GuestNetTcp tcp;
static Service service;
static uint8_t in[GUESTNET_FRAME_MAX];
static uint8_t out[GUESTNET_FRAME_MAX];

static void init(void) {
	service = (Service){0};
	GuestNetStream stream = {open_service, write_service, read_service,
							 close_service, &service};
	guestnet_tcp_init(&tcp, gateway_ip, gateway_mac, 8080, &stream);
}

static Parsed send_guest(uint8_t flags, uint32_t seq, uint32_t ack,
						 uint16_t window, uint16_t port, const char* data,
						 uint64_t time_us) {
	size_t size = segment(in, flags, seq, ack, window, port, data);
	size_t reply = guestnet_tcp_receive(&tcp, in, size, out, time_us);
	return reply ? parse(out, reply) : (Parsed){0};
}

static Parsed step(uint64_t time_us) {
	size_t size = guestnet_tcp_step(&tcp, out, time_us);
	return size ? parse(out, size) : (Parsed){0};
}

static uint32_t handshake(uint32_t guest_seq, uint16_t window) {
	Parsed p = send_guest(SYN, guest_seq, 0, window, 8080, NULL, 0);
	CHECK(p.valid && p.flags == (SYN | ACK) && p.ack == guest_seq + 1);
	CHECK(p.mss == 1460 && p.source == 8080 && p.destination == GUEST_PORT);
	CHECK(p.window == GUESTNET_TCP_WINDOW);
	Parsed none =
		send_guest(ACK, guest_seq + 1, p.seq + 1, window, 8080, NULL, 0);
	CHECK(!none.valid);
	return p.seq + 1;
}

static void exchanges_a_request_and_reply(void) {
	init();
	uint32_t ours = handshake(1000, 8760);
	Parsed p =
		send_guest(ACK | PSH, 1001, ours, 8760, 8080, "POST / HTTP/1.0\r\n", 0);
	CHECK(p.valid && p.flags == ACK && p.ack == 1018 && p.seq == ours &&
		  p.data_size == 0);
	p = send_guest(ACK | PSH, 1001, ours, 8760, 8080, "POST / HTTP/1.0\r\n", 0);
	CHECK(p.valid && p.ack == 1018);
	p = send_guest(ACK | PSH, 1030, ours, 8760, 8080, "future", 0);
	CHECK(p.valid && p.ack == 1018);
	p = send_guest(ACK | PSH, 1010, ours, 8760, 8080, "TP/1.0\r\n\r\n", 0);
	CHECK(p.valid && p.ack == 1020);
	CHECK(service.received_size == 19 &&
		  memcmp(service.received, "POST / HTTP/1.0\r\n\r\n", 19) == 0);
	static char reply[3001];
	memset(reply, 'r', 3000);
	service.reply = reply;
	service.end = 1;
	Parsed first = step(0);
	Parsed second = step(0);
	Parsed third = step(0);
	CHECK(first.valid && first.seq == ours && first.data_size == 1460 &&
		  first.ack == 1020);
	CHECK(second.valid && second.seq == ours + 1460 &&
		  second.data_size == 1460);
	CHECK(third.valid && third.seq == ours + 2920 && third.data_size == 80);
	Parsed fin = step(0);
	CHECK(fin.valid && fin.flags == (FIN | ACK) && fin.seq == ours + 3000);
	CHECK(!step(0).valid);
	p = send_guest(ACK, 1020, ours + 1460, 8760, 8080, NULL, 0);
	CHECK(!p.valid && service.closed == 0);
	p = send_guest(ACK, 1020, ours + 3001, 8760, 8080, NULL, 0);
	CHECK(!p.valid && service.closed == 0);
	p = send_guest(FIN | ACK, 1020, ours + 3001, 8760, 8080, NULL, 0);
	CHECK(p.valid && p.flags == ACK && p.ack == 1021 && p.seq == ours + 3001);
	CHECK(service.finished && service.closed == 1);
	p = send_guest(FIN | ACK, 1020, ours + 3001, 8760, 8080, NULL, 0);
	CHECK(p.valid && p.flags == RST && p.seq == ours + 3001);
}

static void respects_the_window_and_retransmits(void) {
	init();
	uint32_t ours = handshake(5000, 1000);
	static char reply[2501];
	memset(reply, 'w', 2500);
	service.reply = reply;
	Parsed p = step(0);
	CHECK(p.valid && p.data_size == 1000 && p.seq == ours);
	CHECK(!step(0).valid);
	CHECK(!step(10).valid);
	p = step(GUESTNET_TCP_RETRANSMIT_US);
	CHECK(p.valid && p.seq == ours && p.data_size == 1000);
	p = send_guest(ACK, 5001, ours + 1000, 2000, 8080, NULL,
				   GUESTNET_TCP_RETRANSMIT_US);
	CHECK(!p.valid);
	p = step(GUESTNET_TCP_RETRANSMIT_US);
	CHECK(p.valid && p.seq == ours + 1000 && p.data_size == 1460);
	p = send_guest(ACK, 5001, ours + 9999, 2000, 8080, NULL,
				   GUESTNET_TCP_RETRANSMIT_US);
	CHECK(p.valid && p.flags == ACK && p.seq == ours + 2460);
}

static void uses_the_default_mss_without_the_option(void) {
	init();
	syn_mss = 0;
	uint32_t ours = handshake(6000, 8760);
	syn_mss = 1460;
	service.reply =
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"0123456789012345678901234567890123456789012345678901234567890123456789"
		"012345678901234567890123456789012345678901234567890123456789012345678"
		"9";
	Parsed p = step(0);
	CHECK(p.valid && p.seq == ours && p.data_size == 536);
	p = step(0);
	CHECK(p.valid && p.seq == ours + 536 && p.data_size == 24);
}

static void guest_closes_first(void) {
	init();
	uint32_t ours = handshake(7000, 8760);
	Parsed p = send_guest(FIN | ACK, 7001, ours, 8760, 8080, NULL, 0);
	CHECK(p.valid && p.ack == 7002 && service.finished && service.closed == 0);
	service.reply = "bye";
	service.end = 1;
	p = step(0);
	CHECK(p.valid && p.data_size == 3);
	p = step(0);
	CHECK(p.valid && p.flags == (FIN | ACK) && p.seq == ours + 3);
	p = send_guest(ACK, 7002, ours + 4, 8760, 8080, NULL, 0);
	CHECK(!p.valid && service.closed == 1);
}

static void resets_what_nobody_serves(void) {
	init();
	Parsed p = send_guest(SYN, 42, 0, 8760, 80, NULL, 0);
	CHECK(p.valid && p.flags == (RST | ACK) && p.seq == 0 && p.ack == 43);
	CHECK(p.source == 80 && p.destination == GUEST_PORT);
	p = send_guest(ACK, 42, 777, 8760, 8080, "x", 0);
	CHECK(p.valid && p.flags == RST && p.seq == 777);
	p = send_guest(RST, 42, 0, 8760, 8080, NULL, 0);
	CHECK(!p.valid);
	service.refuse = 1;
	p = send_guest(SYN, 42, 0, 8760, 8080, NULL, 0);
	CHECK(p.valid && p.flags == (RST | ACK) && service.closed == 0);
	GuestNetTcp none;
	guestnet_tcp_init(&none, gateway_ip, gateway_mac, 8080, NULL);
	size_t size = segment(in, SYN, 42, 0, 8760, 8080, NULL);
	size = guestnet_tcp_receive(&none, in, size, out, 0);
	CHECK(size && parse(out, size).flags == (RST | ACK));
}

static void guest_reset_and_service_abort(void) {
	init();
	uint32_t ours = handshake(100, 8760);
	CHECK(!send_guest(RST, 101, 0, 8760, 8080, NULL, 0).valid &&
		  service.closed == 1);
	ours = handshake(200, 8760);
	service.abort = 1;
	Parsed p = step(0);
	CHECK(p.valid && p.flags == (RST | ACK) && p.seq == ours &&
		  service.closed == 2);
}

static void ignores_corrupt_segments(void) {
	init();
	size_t size = segment(in, SYN, 1, 0, 8760, 8080, NULL);
	in[14 + 20 + 16] ^= 1U;
	CHECK(guestnet_tcp_receive(&tcp, in, size, out, 0) == 0);
	size = segment(in, SYN, 1, 0, 8760, 8080, NULL);
	in[14 + 10] ^= 1U;
	CHECK(guestnet_tcp_receive(&tcp, in, size, out, 0) == 0);
	size = segment(in, SYN, 1, 0, 8760, 8080, NULL);
	CHECK(guestnet_tcp_receive(&tcp, in, size - 30, out, 0) == 0);
	CHECK(tcp.slot[0].state == TCP_FREE);
}

static void syn_retransmission_gets_the_same_answer(void) {
	init();
	Parsed a = send_guest(SYN, 9, 0, 8760, 8080, NULL, 0);
	Parsed b = send_guest(SYN, 9, 0, 8760, 8080, NULL, 0);
	CHECK(a.valid && b.valid && a.seq == b.seq && b.flags == (SYN | ACK));
	Parsed c = step(GUESTNET_TCP_RETRANSMIT_US);
	CHECK(c.valid && c.flags == (SYN | ACK) && c.seq == a.seq);
}

typedef struct {
	uint8_t frame[GUESTNET_FRAME_MAX];
	size_t size;
	unsigned count;
} Sink;

static int sink(void* context, const uint8_t* frame, size_t size,
				uint64_t time_us) {
	Sink* s = context;
	(void)time_us;
	memcpy(s->frame, frame, size);
	s->size = size;
	s->count++;
	return 0;
}

static void travels_through_the_peer(void) {
	init();
	static GuestNet network;
	static GuestNetPeer peer;
	static GuestNetTcp served;
	static Sink delivered;
	memcpy(network.mac, guest_mac, 6);
	network.receive = sink;
	network.guest = &delivered;
	guestnet_peer_init(&peer, &network, 0);
	GuestNetStream stream = {open_service, write_service, read_service,
							 close_service, &service};
	guestnet_peer_serve(&peer, &served, 8080, &stream);
	size_t size = segment(in, SYN, 1, 0, 8760, 8080, NULL);
	CHECK(guestnet_peer_send(&peer, in, size, 0) == 0);
	CHECK(guestnet_peer_step(&peer, 999) == 0 && delivered.count == 0);
	CHECK(guestnet_peer_step(&peer, 1000) == 0 && delivered.count == 1);
	Parsed p = parse(delivered.frame, delivered.size);
	CHECK(p.valid && p.flags == (SYN | ACK) && p.ack == 2);
	size = segment(in, ACK, 2, p.seq + 1, 8760, 8080, NULL);
	CHECK(guestnet_peer_send(&peer, in, size, 2000) == 0);
	static char reply[20001];
	memset(reply, 'p', 20000);
	service.reply = reply;
	CHECK(guestnet_peer_step(&peer, 2000) == 0 && peer.count == 6);
	CHECK(guestnet_peer_step(&peer, 3000) == 0 && delivered.count == 1 + 6);
}

static void forwards_to_a_real_socket(void) {
	int listener = socket(AF_INET, SOCK_STREAM, 0);
	struct sockaddr_in address = {.sin_family = AF_INET,
								  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t length = sizeof(address);
	CHECK(bind(listener, (struct sockaddr*)&address, sizeof(address)) == 0);
	CHECK(listen(listener, 1) == 0);
	CHECK(getsockname(listener, (struct sockaddr*)&address, &length) == 0);
	char target[32];
	snprintf(target, sizeof(target), "127.0.0.1:%u",
			 (unsigned)ntohs(address.sin_port));
	static GuestNetForward forward;
	CHECK(guestnet_forward_init(&forward, target) == 0);
	CHECK(guestnet_forward_init(&forward, "gateway:8080") == -1);
	CHECK(guestnet_forward_init(&forward, "127.0.0.1:0") == -1);
	CHECK(guestnet_forward_init(&forward, "127.0.0.1") == -1);
	CHECK(guestnet_forward_init(&forward, target) == 0);
	GuestNetStream stream = guestnet_forward_stream(&forward);
	CHECK(stream.open(stream.context, 1) == 0);
	int server = accept(listener, NULL, NULL);
	CHECK(server >= 0);
	CHECK(stream.write(stream.context, 1, (const uint8_t*)"ping", 4) == 0);
	CHECK(stream.write(stream.context, 1, NULL, 0) == 0);
	char got[16] = {0};
	size_t have = 0;
	ssize_t part;
	while ((part = recv(server, got + have, sizeof(got) - 1 - have, 0)) > 0) {
		have += (size_t)part;
	}
	CHECK(have == 4 && strcmp(got, "ping") == 0);
	CHECK(send(server, "pong", 4, 0) == 4);
	close(server);
	uint8_t reply[16];
	size_t received = 0;
	long result;
	for (int i = 0; i < 100000; i++) {
		result = stream.read(stream.context, 1, reply + received,
							 sizeof(reply) - received, 0);
		if (result == GUESTNET_STREAM_END) {
			break;
		}
		if (result > 0) {
			received += (size_t)result;
		}
		usleep(10);
	}
	CHECK(result == GUESTNET_STREAM_END && received == 4 &&
		  memcmp(reply, "pong", 4) == 0);
	stream.close(stream.context, 1);
	CHECK(forward.socket[1] == -1);
	close(listener);
	CHECK(stream.open(stream.context, 2) == -1);
}

int main(void) {
	exchanges_a_request_and_reply();
	respects_the_window_and_retransmits();
	uses_the_default_mss_without_the_option();
	guest_closes_first();
	resets_what_nobody_serves();
	guest_reset_and_service_abort();
	ignores_corrupt_segments();
	syn_retransmission_gets_the_same_answer();
	travels_through_the_peer();
	forwards_to_a_real_socket();
	if (failures) {
		printf("check-tcp: %d failures\n", failures);
		return EXIT_FAILURE;
	}
	printf("check-tcp passed\n");
	return EXIT_SUCCESS;
}
