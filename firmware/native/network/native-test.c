#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "guest-port.h"
#include "pcap.h"
#include "peer.h"

typedef struct {
	uint8_t frame[BRIDGE_FRAME_MAX];
	size_t size;
	unsigned int count;
	uint64_t time_us;
	int failed;
} Sink;

static int receive(void* context, const uint8_t* frame, size_t size,
				   uint64_t time_us) {
	Sink* sink = context;
	memcpy(sink->frame, frame, size);
	sink->size = size;
	sink->count++;
	sink->time_us = time_us;
	return sink->failed;
}

static uint16_t checksum(const uint8_t* bytes, size_t size) {
	uint32_t sum = 0;
	for (size_t i = 0; i < size; i++) {
		sum += (uint32_t)bytes[i] << ((i % 2 == 0) ? 8 : 0);
	}
	while (sum > 0xffffU) {
		sum = (sum & 0xffffU) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

static void seal(uint8_t* bytes, size_t size, size_t offset) {
	bytes[offset] = 0;
	bytes[offset + 1] = 0;
	uint16_t sum = checksum(bytes, size);
	bytes[offset] = (uint8_t)(sum >> 8);
	bytes[offset + 1] = (uint8_t)sum;
}

static void check_mac(void) {
	for (unsigned int first = 0; first < 256; first++) {
		for (unsigned int last = 0; last < 256; last++) {
			uint8_t base[6] = {(uint8_t)first, 1, 2, 3, 4, (uint8_t)last};
			uint8_t mac[6];
			guest_port_derive_mac(base, mac);
			assert((mac[0] & 3) == 2);
			assert(memcmp(mac, base, 6) != 0);
			assert(memcmp(mac + 1, base + 1, 4) == 0);
			uint8_t alias[6];
			memcpy(alias, base, 6);
			guest_port_derive_mac(alias, alias);
			assert(memcmp(mac, alias, 6) == 0);
		}
	}
}

static void make_arp(uint8_t* frame, const uint8_t mac[6]) {
	memset(frame, 0, 60);
	memset(frame, 255, 6);
	memcpy(frame + 6, mac, 6);
	const uint8_t arp[] = {8, 6, 0, 1, 8, 0, 6, 4, 0, 1};
	memcpy(frame + 12, arp, sizeof(arp));
	memcpy(frame + 22, mac, 6);
	const uint8_t ip[] = {10, 0, 2, 15};
	memcpy(frame + 28, ip, 4);
	memcpy(frame + 38, ip, 4);
	frame[41] = 2;
}

static size_t make_echo(uint8_t* frame, const uint8_t mac[6], int options) {
	memset(frame, 0, BRIDGE_FRAME_MAX);
	const uint8_t gateway[] = {2, 0, 0, 0, 2, 2};
	memcpy(frame, gateway, 6);
	memcpy(frame + 6, mac, 6);
	frame[12] = 8;
	size_t header = options ? 24 : 20;
	frame[14] = (uint8_t)(0x40U | (header / 4));
	frame[17] = (uint8_t)(header + 13);
	frame[18] = 0x12;
	frame[19] = 0x34;
	frame[22] = 64;
	frame[23] = 1;
	const uint8_t source[] = {10, 0, 2, 15};
	memcpy(frame + 26, source, 4);
	memset(frame + 30, 1, 4);
	if (options) {
		frame[34] = 1;
		frame[35] = 1;
		frame[36] = 1;
	}
	uint8_t* icmp = frame + 14 + header;
	icmp[0] = 8;
	icmp[4] = 0x23;
	icmp[5] = 0x45;
	icmp[7] = 7;
	memcpy(icmp + 8, "hello", 5);
	seal(icmp, 13, 2);
	seal(frame + 14, header, 10);
	return 14 + header + 13;
}

static void check_peer(void) {
	Sink sink = {0};
	GuestPort network = {.receive = receive, .guest = &sink};
	const uint8_t base[] = {0, 1, 2, 3, 4, 5};
	guest_port_derive_mac(base, network.mac);
	GuestNetPeer peer;
	guestnet_peer_init(&peer, &network, 0);
	network.send = guestnet_peer_send;
	network.link = &peer;
	uint8_t frame[BRIDGE_FRAME_MAX];
	make_arp(frame, network.mac);
	assert(guest_port_transmit(&network, frame, 60, 42) == 0);
	assert(guestnet_peer_step(&peer, 1041) == 0);
	assert(sink.count == 0);
	assert(guestnet_peer_step(&peer, 1042) == 0);
	assert(sink.count == 1 && sink.size == 60 && sink.time_us == 1042);
	assert(memcmp(sink.frame, network.mac, 6) == 0);
	assert(sink.frame[21] == 2);
	assert(memcmp(sink.frame + 22, sink.frame + 6, 6) == 0);
	assert(memcmp(sink.frame + 32, network.mac, 6) == 0);
	assert(memcmp(sink.frame + 38, frame + 28, 4) == 0);
	for (int options = 0; options < 2; options++) {
		size_t size = make_echo(frame, network.mac, options);
		assert(guest_port_transmit(&network, frame, size, 2000) == 0);
		assert(guestnet_peer_step(&peer, 3000) == 0);
		assert(sink.count == (unsigned int)(options + 2));
		assert(memcmp(sink.frame, network.mac, 6) == 0);
		assert(memcmp(sink.frame + 6, frame, 6) == 0);
		assert(sink.frame[22] == 63 && sink.frame[23] == 1);
		assert(memcmp(sink.frame + 26, frame + 30, 4) == 0);
		assert(memcmp(sink.frame + 30, frame + 26, 4) == 0);
		assert(sink.frame[14] == 0x45 && sink.frame[17] == 33);
		assert(checksum(sink.frame + 14, 20) == 0);
		assert(sink.frame[34] == 0 && sink.frame[35] == 0);
		assert(checksum(sink.frame + 34, 13) == 0);
		assert(memcmp(sink.frame + 38, frame + 14 + (options ? 24 : 20) + 4,
					  9) == 0);
	}
	sink.failed = 1;
	make_arp(frame, network.mac);
	assert(guest_port_transmit(&network, frame, 60, 3000) == 0);
	assert(guestnet_peer_step(&peer, 4000) == 0 && peer.count == 0);
	sink.failed = 0;
	unsigned int before = sink.count;
	size_t size = make_echo(frame, network.mac, 0);
	frame[42] ^= 1;
	assert(guest_port_transmit(&network, frame, size, 3000) == 0);
	assert(guestnet_peer_step(&peer, 4000) == 0);
	assert(sink.count == before);
	size = make_echo(frame, network.mac, 0);
	frame[20] = 0x20;
	seal(frame + 14, 20, 10);
	assert(guest_port_transmit(&network, frame, size, 4000) == 0);
	assert(guestnet_peer_step(&peer, 5000) == 0);
	assert(sink.count == before);
	size = make_echo(frame, network.mac, 0);
	frame[22] = 1;
	seal(frame + 14, 20, 10);
	assert(guest_port_transmit(&network, frame, size, 5000) == 0);
	assert(guestnet_peer_step(&peer, 6000) == 0);
	assert(sink.count == before);
	make_arp(frame, network.mac);
	for (size_t truncated = 14; truncated < 42; truncated++) {
		assert(guest_port_transmit(&network, frame, truncated, 6000) == 0);
	}
	assert(guestnet_peer_step(&peer, 7000) == 0 && sink.count == before);
	peer.silent = 1;
	assert(guest_port_transmit(&network, frame, 60, 7000) == 0);
	assert(guestnet_peer_step(&peer, 8000) == 0 && sink.count == before);
	peer.silent = 0;
	for (size_t i = 0; i < GUESTNET_PEER_QUEUE; i++) {
		assert(guest_port_transmit(&network, frame, 60, 8000) == 0);
	}
	assert(guest_port_transmit(&network, frame, 60, 8000) == -1);
	assert(guestnet_peer_step(&peer, 9000) == 0);
	assert(sink.count == before + GUESTNET_PEER_QUEUE);
	assert(guest_port_transmit(&network, frame, 13, 9000) == -1);
	assert(guest_port_receive(&network, frame, 1515, 9000) == -1);
	assert(guest_port_transmit(&network, frame, 60, UINT64_MAX) == -1);
	Sink capture = {.failed = -1};
	network.capture = receive;
	network.capture_context = &capture;
	assert(guest_port_transmit(&network, frame, 60, 9000) == -1);
	assert(capture.count == 1 && peer.count == 0);
	network.capture = NULL;
	sink.failed = -1;
	assert(guest_port_transmit(&network, frame, 60, 10000) == 0);
	assert(guestnet_peer_step(&peer, 11000) == -1);
}

static void check_pcap(const char* path) {
	GuestNetPcap capture;
	assert(guestnet_pcap_open(&capture, path) == 0);
	uint8_t frame[60] = {0};
	assert(guestnet_pcap_write(&capture, frame, sizeof(frame), 1234567) == 0);
	assert(guestnet_pcap_close(&capture) == 0);
	FILE* file = fopen(path, "rb");
	assert(file != NULL);
	uint8_t bytes[101];
	assert(fread(bytes, 1, sizeof(bytes), file) == 100);
	assert(fclose(file) == 0);
	const uint8_t header[] = {0xd4, 0xc3, 0xb2, 0xa1, 2, 0, 4,    0, 0,    0,
							  0,    0,    0,    0,    0, 0, 0xea, 5, 0,    0,
							  1,    0,    0,    0,    1, 0, 0,    0, 0x47, 0x94,
							  3,    0,    60,   0,    0, 0, 60,   0, 0,    0};
	assert(memcmp(bytes, header, sizeof(header)) == 0);
	assert(memcmp(bytes + sizeof(header), frame, sizeof(frame)) == 0);
	assert(guestnet_pcap_open(&capture, path) == 0);
	assert(guestnet_pcap_write(&capture, frame, 60, UINT64_MAX) == -1);
	assert(guestnet_pcap_close(&capture) == -1);
}

int main(int argc, char** argv) {
	if (argc != 2) {
		fprintf(stderr, "Usage: %s PCAP_TEST_FILE\n", argv[0]);
		return 2;
	}
	check_mac();
	check_peer();
	check_pcap(argv[1]);
	puts("Guest network MAC, ARP, routed ICMP, virtual queue and pcap passed");
	return 0;
}
