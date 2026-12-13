#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "guestnet.h"
#include "peer.h"

static const uint8_t mac[6] = {2, 1, 2, 3, 4, 5};
static const uint8_t router_mac[6] = {2, 0, 0, 0, 2, 2};
static const uint8_t address[4] = {10, 0, 2, 15};
static const uint8_t router[4] = {10, 0, 2, 2};
static const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};

typedef struct {
	uint8_t frame[GUESTNET_FRAME_MAX];
	size_t size;
	unsigned int count;
	uint64_t time_us;
} Sink;

typedef struct {
	GuestNet network;
	GuestNetPeer peer;
	Sink sink;
} Test;

static int receive(void* context, const uint8_t* frame, size_t size,
				   uint64_t time_us) {
	Sink* sink = context;
	memcpy(sink->frame, frame, size);
	sink->size = size;
	sink->count++;
	sink->time_us = time_us;
	return 0;
}

static void init(Test* test) {
	*test = (Test){0};
	memcpy(test->network.mac, mac, 6);
	test->network.receive = receive;
	test->network.guest = &test->sink;
	test->network.send = guestnet_peer_send;
	test->network.link = &test->peer;
	guestnet_peer_init(&test->peer, &test->network, 0);
}

static uint16_t get16(const uint8_t* bytes) {
	return (uint16_t)((uint16_t)bytes[0] * 256U + bytes[1]);
}

static void put16(uint8_t* bytes, uint16_t value) {
	bytes[0] = (uint8_t)(value / 256U);
	bytes[1] = (uint8_t)value;
}

static uint16_t sum16(const uint8_t* bytes, size_t size) {
	uint32_t sum = 0;
	for (size_t i = 0; i < size; i++) {
		sum += (uint32_t)bytes[i] << (i % 2 == 0 ? 8 : 0);
	}
	while (sum > 65535U) {
		sum = (sum & 65535U) + (sum >> 16);
	}
	return (uint16_t)~sum;
}

static uint16_t udp_sum(const uint8_t* frame) {
	size_t header = (size_t)(frame[14] & 15U) * 4;
	const uint8_t* udp = frame + 14 + header;
	size_t size = get16(udp + 4);
	assert(size <= GUESTNET_FRAME_MAX - 12);
	uint8_t data[GUESTNET_FRAME_MAX] = {0};
	memcpy(data, frame + 26, 8);
	data[9] = 17;
	put16(data + 10, (uint16_t)size);
	memcpy(data + 12, udp, size);
	return sum16(data, 12 + size);
}

static void seal(uint8_t* frame) {
	size_t header = (size_t)(frame[14] & 15U) * 4;
	put16(frame + 24, 0);
	put16(frame + 24, sum16(frame + 14, header));
	uint8_t* udp = frame + 14 + header;
	put16(udp + 6, 0);
	uint16_t value = udp_sum(frame);
	put16(udp + 6, value == 0 ? 65535U : value);
}

static size_t request(uint8_t* frame, uint8_t message, const uint8_t* requested,
					  const uint8_t* server, int configured, int broadcast_flag,
					  int ip_options) {
	memset(frame, 0, GUESTNET_FRAME_MAX);
	memcpy(frame, configured ? router_mac : broadcast, 6);
	memcpy(frame + 6, mac, 6);
	put16(frame + 12, 0x0800);
	size_t header = ip_options ? 24 : 20;
	frame[14] = (uint8_t)(0x40U | (header / 4));
	put16(frame + 16, (uint16_t)(header + 8 + 300));
	put16(frame + 18, 1234);
	frame[22] = 128;
	frame[23] = 17;
	if (configured) {
		memcpy(frame + 26, address, 4);
		memcpy(frame + 30, router, 4);
	} else {
		memcpy(frame + 30, broadcast, 4);
	}
	if (ip_options) {
		memset(frame + 34, 1, 4);
	}
	uint8_t* udp = frame + 14 + header;
	put16(udp, 68);
	put16(udp + 2, 67);
	put16(udp + 4, 8 + 300);
	uint8_t* bootp = udp + 8;
	bootp[0] = 1;
	bootp[1] = 1;
	bootp[2] = 6;
	bootp[4] = 0x12;
	bootp[5] = 0x34;
	bootp[6] = 0x56;
	bootp[7] = 0x78;
	bootp[9] = 5;
	if (broadcast_flag) {
		bootp[10] = 128;
	}
	if (configured) {
		memcpy(bootp + 12, address, 4);
	}
	memcpy(bootp + 28, mac, 6);
	const uint8_t cookie[4] = {99, 130, 83, 99};
	memcpy(bootp + 236, cookie, 4);
	uint8_t* options = bootp + 240;
	const uint8_t common[] = {0,  53, 1,  message, 61, 7, 1,   2,   1,   2,  3,
							  4,  5,  55, 7,       1,  3, 6,   15,  44,  46, 47,
							  57, 2,  2,  64,      12, 4, 'T', 'E', 'S', 'T'};
	memcpy(options, common, sizeof(common));
	size_t offset = sizeof(common);
	if (requested != NULL) {
		options[offset++] = 50;
		options[offset++] = 4;
		memcpy(options + offset, requested, 4);
		offset += 4;
	}
	if (server != NULL) {
		options[offset++] = 54;
		options[offset++] = 4;
		memcpy(options + offset, server, 4);
		offset += 4;
	}
	options[offset] = 255;
	seal(frame);
	return 14 + header + 8 + 300;
}

static const uint8_t* option(const Sink* sink, uint8_t tag, size_t expected) {
	const uint8_t* bootp = sink->frame + 42;
	for (size_t i = 240; i < sink->size - 42;) {
		uint8_t current = bootp[i++];
		if (current == 255) {
			return NULL;
		}
		if (current == 0) {
			continue;
		}
		assert(i < sink->size - 42);
		size_t size = bootp[i++];
		assert(size <= sink->size - 42 - i);
		if (current == tag) {
			assert(size == expected);
			return bootp + i;
		}
		i += size;
	}
	assert(0);
	return NULL;
}

static void check_reply(const Sink* sink, const uint8_t* frame, uint8_t message,
						int broadcast_reply, int configured) {
	assert(sink->size == 342);
	assert(memcmp(sink->frame, broadcast_reply ? broadcast : mac, 6) == 0);
	assert(memcmp(sink->frame + 6, router_mac, 6) == 0);
	assert(get16(sink->frame + 12) == 0x0800);
	assert(sink->frame[14] == 0x45 && sink->frame[23] == 17);
	assert(get16(sink->frame + 16) == 328);
	assert(sum16(sink->frame + 14, 20) == 0);
	assert(memcmp(sink->frame + 26, router, 4) == 0);
	assert(memcmp(sink->frame + 30, broadcast_reply ? broadcast : address, 4) ==
		   0);
	assert(get16(sink->frame + 34) == 67 && get16(sink->frame + 36) == 68);
	assert(get16(sink->frame + 38) == 308);
	assert(get16(sink->frame + 40) != 0 && udp_sum(sink->frame) == 0);
	const uint8_t* bootp = sink->frame + 42;
	const uint8_t* input = frame + 14 + (size_t)(frame[14] & 15U) * 4 + 8;
	assert(bootp[0] == 2 && bootp[1] == 1 && bootp[2] == 6 && bootp[3] == 0);
	assert(memcmp(bootp + 4, input + 4, 4) == 0);
	assert(get16(bootp + 8) == 0);
	assert(memcmp(bootp + 10, input + 10, 2) == 0);
	assert(memcmp(bootp + 28, input + 28, 16) == 0);
	assert(memcmp(bootp + 236, input + 236, 4) == 0);
	assert(*option(sink, 53, 1) == message);
	assert(memcmp(option(sink, 54, 4), router, 4) == 0);
	assert(option(sink, 50, 4) == NULL && option(sink, 55, 1) == NULL);
	const uint8_t zero[4] = {0};
	if (message == 6) {
		assert(memcmp(bootp + 12, zero, 4) == 0);
		assert(memcmp(bootp + 16, zero, 4) == 0);
		assert(option(sink, 51, 4) == NULL && option(sink, 1, 4) == NULL);
		return;
	}
	assert(memcmp(bootp + 12, configured ? address : zero, 4) == 0);
	assert(memcmp(bootp + 16, address, 4) == 0);
	const uint8_t mask[4] = {255, 255, 255, 0};
	const uint8_t lease[4] = {0, 0, 0, 120};
	const uint8_t renewal[4] = {0, 0, 0, 60};
	const uint8_t rebind[4] = {0, 0, 0, 105};
	assert(memcmp(option(sink, 1, 4), mask, 4) == 0);
	assert(memcmp(option(sink, 3, 4), router, 4) == 0);
	assert(option(sink, 1, 4) < option(sink, 3, 4));
	assert(memcmp(option(sink, 51, 4), lease, 4) == 0);
	assert(memcmp(option(sink, 58, 4), renewal, 4) == 0);
	assert(memcmp(option(sink, 59, 4), rebind, 4) == 0);
}

static void exchange(Test* test, const uint8_t* frame, size_t size,
					 uint64_t time_us) {
	unsigned int count = test->sink.count;
	assert(guestnet_transmit(&test->network, frame, size, time_us) == 0);
	assert(guestnet_peer_step(&test->peer, time_us + 999) == 0);
	assert(test->sink.count == count);
	assert(guestnet_peer_step(&test->peer, time_us + 1000) == 0);
	assert(test->sink.count == count + 1);
	assert(test->sink.time_us == time_us + 1000);
}

static void ignored(Test* test, const uint8_t* frame, size_t size) {
	unsigned int count = test->sink.count;
	assert(guestnet_transmit(&test->network, frame, size, 1000000000) == 0);
	assert(guestnet_peer_step(&test->peer, 1000001000) == 0);
	assert(test->sink.count == count);
}

static void check_exchange(void) {
	Test test;
	init(&test);
	uint8_t frame[GUESTNET_FRAME_MAX];
	for (int flag = 0; flag <= 1; flag++) {
		size_t size = request(frame, 1, NULL, NULL, 0, flag, flag);
		exchange(&test, frame, size, 0);
		check_reply(&test.sink, frame, 2, flag, 0);
		Sink first = test.sink;
		exchange(&test, frame, size, 10000);
		assert(test.sink.size == first.size);
		assert(memcmp(test.sink.frame, first.frame, first.size) == 0);
		size = request(frame, 3, address, router, 0, flag, 0);
		exchange(&test, frame, size, 20000);
		check_reply(&test.sink, frame, 5, flag, 0);
	}
	size_t size = request(frame, 1, NULL, NULL, 0, 0, 0);
	const uint8_t microsoft[] = {53, 1, 1,  61, 7,   1,   2,   1,   2, 3,
								 4,  5, 12, 5,  'T', 'E', 'S', 'T', 0, 255};
	memset(frame + 282, 0, 60);
	memcpy(frame + 282, microsoft, sizeof(microsoft));
	seal(frame);
	exchange(&test, frame, size, 25000);
	check_reply(&test.sink, frame, 2, 0, 0);
	size = request(frame, 3, address, NULL, 0, 1, 0);
	exchange(&test, frame, size, 30000);
	check_reply(&test.sink, frame, 5, 1, 0);
	size = request(frame, 3, NULL, NULL, 1, 0, 0);
	exchange(&test, frame, size, 60000000);
	check_reply(&test.sink, frame, 5, 0, 1);
	memcpy(frame, broadcast, 6);
	memcpy(frame + 30, broadcast, 4);
	frame[52] = 128;
	seal(frame);
	exchange(&test, frame, size, 105000000);
	check_reply(&test.sink, frame, 5, 0, 1);
	const uint8_t wrong[4] = {192, 168, 1, 5};
	size = request(frame, 3, wrong, router, 0, 0, 0);
	exchange(&test, frame, size, 110000000);
	check_reply(&test.sink, frame, 6, 1, 0);
	size = request(frame, 3, wrong, NULL, 0, 0, 0);
	exchange(&test, frame, size, 120000000);
	check_reply(&test.sink, frame, 6, 1, 0);
	size = request(frame, 3, NULL, NULL, 1, 0, 0);
	memcpy(frame + 54, wrong, 4);
	seal(frame);
	exchange(&test, frame, size, 130000000);
	check_reply(&test.sink, frame, 6, 1, 0);
}

static void check_rejected(void) {
	Test test;
	init(&test);
	uint8_t frame[GUESTNET_FRAME_MAX];
	uint8_t valid[GUESTNET_FRAME_MAX];
	size_t size = request(valid, 1, NULL, NULL, 0, 1, 0);
	for (size_t truncated = 14; truncated < size; truncated++) {
		ignored(&test, valid, truncated);
	}
	const size_t corrupt[] = {0,  6,  14, 16, 20, 23, 24, 30, 34, 36,
							  38, 40, 42, 43, 44, 45, 66, 70, 278};
	for (size_t i = 0; i < sizeof(corrupt) / sizeof(corrupt[0]); i++) {
		memcpy(frame, valid, sizeof(frame));
		frame[corrupt[i]] ^= 1;
		ignored(&test, frame, size);
	}
	const size_t semantic[] = {20, 23, 30, 34, 36, 42, 43, 44, 45, 66, 70, 278};
	for (size_t i = 0; i < sizeof(semantic) / sizeof(semantic[0]); i++) {
		memcpy(frame, valid, sizeof(frame));
		frame[semantic[i]] ^= 1;
		seal(frame);
		ignored(&test, frame, size);
	}
	for (size_t length = 0; length < 248; length++) {
		memcpy(frame, valid, sizeof(frame));
		put16(frame + 38, (uint16_t)length);
		put16(frame + 40, 0);
		ignored(&test, frame, size);
	}
	memcpy(frame, valid, sizeof(frame));
	put16(frame + 38, 1000);
	ignored(&test, frame, size);
	for (size_t length = 0; length < 20 + 8 + 240; length++) {
		memcpy(frame, valid, sizeof(frame));
		put16(frame + 16, (uint16_t)length);
		seal(frame);
		ignored(&test, frame, size);
	}
	const uint8_t malformed[][8] = {
		{53, 1, 1, 50, 255},       {53, 2, 1, 1, 255},
		{53, 1, 1, 53, 1, 1, 255}, {53, 1, 1, 54, 1, 2, 255},
		{53, 1, 1, 50, 1, 2, 255}, {53, 1, 1, 0, 0, 0, 0, 0},
		{55, 3, 1, 3, 6, 255},     {53, 1, 0, 255},
		{53, 1, 0, 53, 1, 1, 255}};
	for (size_t i = 0; i < sizeof(malformed) / sizeof(malformed[0]); i++) {
		memcpy(frame, valid, sizeof(frame));
		memset(frame + 282, 0, 60);
		memcpy(frame + 282, malformed[i], sizeof(malformed[i]));
		seal(frame);
		ignored(&test, frame, size);
	}
	const uint8_t other[4] = {10, 0, 2, 3};
	size = request(frame, 3, address, other, 0, 1, 0);
	ignored(&test, frame, size);
	size = request(frame, 3, NULL, NULL, 0, 1, 0);
	ignored(&test, frame, size);
	size = request(frame, 3, address, router, 1, 1, 0);
	ignored(&test, frame, size);
	size = request(frame, 1, NULL, NULL, 1, 1, 0);
	ignored(&test, frame, size);
	for (uint8_t type = 4; type <= 8; type++) {
		size = request(frame, type, address, router, 0, 1, 0);
		ignored(&test, frame, size);
	}
	size = request(frame, 1, NULL, NULL, 0, 1, 0);
	put16(frame + 40, 0);
	exchange(&test, frame, size, 2000000000);
	check_reply(&test.sink, frame, 2, 1, 0);
}

static void check_controls(void) {
	Test test;
	init(&test);
	uint8_t frame[GUESTNET_FRAME_MAX];
	size_t size = request(frame, 1, NULL, NULL, 0, 1, 0);
	test.peer.no_lease = 1;
	ignored(&test, frame, size);
	test.peer.no_lease = 0;
	test.peer.silent = 1;
	ignored(&test, frame, size);
	test.peer.silent = 0;
	test.peer.no_lease = 1;
	memset(frame, 0, sizeof(frame));
	memcpy(frame, broadcast, 6);
	memcpy(frame + 6, mac, 6);
	const uint8_t arp[] = {8, 6, 0, 1, 8, 0, 6, 4, 0, 1};
	memcpy(frame + 12, arp, sizeof(arp));
	memcpy(frame + 22, mac, 6);
	memcpy(frame + 28, address, 4);
	memcpy(frame + 38, router, 4);
	exchange(&test, frame, 60, 2000000000);
	assert(test.sink.frame[21] == 2);
	memset(frame, 0, sizeof(frame));
	memcpy(frame, router_mac, 6);
	memcpy(frame + 6, mac, 6);
	put16(frame + 12, 0x0800);
	frame[14] = 0x45;
	put16(frame + 16, 28);
	frame[22] = 64;
	frame[23] = 1;
	memcpy(frame + 26, address, 4);
	memset(frame + 30, 1, 4);
	frame[34] = 8;
	put16(frame + 36, sum16(frame + 34, 8));
	put16(frame + 24, sum16(frame + 14, 20));
	exchange(&test, frame, 60, 2000010000);
	assert(test.sink.frame[34] == 0 && test.sink.frame[22] == 63);
	assert(sum16(test.sink.frame + 34, 8) == 0);
}

int main(void) {
	check_exchange();
	check_rejected();
	check_controls();
	puts(
		"DHCP wire format, offer, selection, reboot, renewal, rebinding, NAK, "
		"malformed frames and controls passed");
	return 0;
}
