#include "ethernet.h"

#include <assert.h>
#include <pthread.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "pcap.h"
#include "peer.h"

static const uint8_t base[6] = {0x24, 0x6f, 0x28, 0, 0, 1};
static const uint8_t guest_mac[6] = {0x26, 0x6f, 0x28, 0, 0, 1};

typedef struct {
	GuestNetPcap capture;
	EthernetPacket packets[32];
	unsigned count;
} Station;

static void open_station(Station* station, const char* directory,
						 const char* name) {
	char path[1024];
	assert(snprintf(path, sizeof(path), "%s/%s.pcap", directory, name) > 0);
	assert(guestnet_pcap_open(&station->capture, path) == 0);
}

static int station_receive(void* context, const uint8_t* frame, size_t size,
						   uint64_t time_us) {
	Station* station = context;
	assert(station->count < 32);
	EthernetPacket* packet = &station->packets[station->count++];
	memcpy(packet->bytes, frame, size);
	packet->size = size;
	packet->time_us = time_us;
	return guestnet_pcap_write(&station->capture, frame, size, time_us);
}

static void make_frame(uint8_t* frame, const uint8_t destination[6],
					   size_t size, uint8_t id) {
	memset(frame, id, size);
	memcpy(frame, destination, 6);
	const uint8_t source[6] = {2, 0, 0, 0, 2, 2};
	memcpy(frame + 6, source, 6);
	frame[12] = 0x88;
	frame[13] = 0xb5;
}

static void assert_packet(const Station* station, unsigned index,
						  const uint8_t* frame, size_t size, uint64_t time_us) {
	assert(index < station->count);
	const EthernetPacket* packet = &station->packets[index];
	assert(packet->size == size);
	assert(packet->time_us == time_us);
	assert(memcmp(packet->bytes, frame, size) == 0);
}

static void routing(const char* directory) {
	Ethernet ethernet;
	ethernet_init(&ethernet, base);
	Station wire = {0}, device = {0}, guest = {0}, output = {0};
	open_station(&wire, directory, "routing-wire-input");
	open_station(&device, directory, "routing-device");
	open_station(&guest, directory, "routing-guest");
	open_station(&output, directory, "routing-wire-output");
	const struct {
		uint8_t destination[6];
		unsigned routes;
		size_t size;
	} cases[] = {
		{{0x24, 0x6f, 0x28, 0, 0, 1}, ETHERNET_DEVICE, 60},
		{{0x26, 0x6f, 0x28, 0, 0, 1}, ETHERNET_GUEST, 60},
		{{255, 255, 255, 255, 255, 255}, ETHERNET_DEVICE | ETHERNET_GUEST, 60},
		{{1, 0, 0x5e, 0, 0, 1}, ETHERNET_DEVICE | ETHERNET_GUEST, 60},
		{{0x33, 0x33, 0, 0, 0, 1}, ETHERNET_DEVICE | ETHERNET_GUEST, 60},
		{{2, 0, 0, 0, 0, 9}, 0, 60},
		{{0x26, 0x6f, 0x28, 0, 0, 1}, ETHERNET_GUEST, 14},
		{{0x26, 0x6f, 0x28, 0, 0, 1}, ETHERNET_GUEST, GUESTNET_FRAME_MAX},
	};
	for (unsigned index = 0; index < sizeof(cases) / sizeof(cases[0]);
		 index++) {
		uint8_t frame[GUESTNET_FRAME_MAX];
		make_frame(frame, cases[index].destination, cases[index].size,
				   (uint8_t)(index + 1));
		uint64_t time = 1000U * (index + 1);
		assert(guestnet_pcap_write(&wire.capture, frame, cases[index].size,
								   time) == 0);
		unsigned routes =
			ethernet_wire_receive(&ethernet, frame, cases[index].size, time);
		assert(routes == cases[index].routes);
		unsigned device_before = device.count;
		unsigned guest_before = guest.count;
		if (routes & ETHERNET_DEVICE) {
			assert(station_receive(&device, frame, cases[index].size, time) ==
				   0);
		}
		assert(guest.count == guest_before);
		assert(ethernet_guest_step(&ethernet, station_receive, &guest) ==
			   ((routes & ETHERNET_GUEST) != 0));
		if (routes & ETHERNET_GUEST) {
			assert_packet(&guest, guest_before, frame, cases[index].size, time);
		}
		assert(device.count ==
			   device_before + ((routes & ETHERNET_DEVICE) != 0));
		assert(guest.count == guest_before + ((routes & ETHERNET_GUEST) != 0));
	}
	assert(device.count == 4 && guest.count == 6);
	uint8_t frame[GUESTNET_FRAME_MAX + 1];
	make_frame(frame, guest_mac, sizeof(frame), 9);
	assert(ethernet_wire_receive(&ethernet, NULL, 60, 9000) == 0);
	assert(ethernet_wire_receive(&ethernet, frame, 13, 9000) == 0);
	assert(ethernet_wire_receive(&ethernet, frame, sizeof(frame), 9000) == 0);
	assert(ethernet_guest_send(&ethernet, NULL, 60, 9000) < 0);
	assert(ethernet_guest_send(&ethernet, frame, 13, 9000) < 0);
	assert(ethernet_guest_send(&ethernet, frame, sizeof(frame), 9000) < 0);
	assert(atomic_load(&ethernet.invalid) == 6);
	assert(atomic_load(&ethernet.filtered) == 1);
	for (unsigned index = 0; index < 3; index++) {
		const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
		make_frame(frame,
				   index == 0   ? base
				   : index == 1 ? guest_mac
								: broadcast,
				   60, (uint8_t)(index + 10));
		memcpy(frame + 6, guest_mac, 6);
		assert(ethernet_guest_send(&ethernet, frame, 60, 10000U + index) == 0);
		assert(output.count == index);
		assert(ethernet_wire_step(&ethernet, station_receive, &output) == 1);
		assert_packet(&output, index, frame, 60, 10000U + index);
		assert(ethernet_guest_step(&ethernet, station_receive, &guest) == 0);
		assert(device.count == 4 && guest.count == 6);
	}
	assert(guestnet_pcap_close(&wire.capture) == 0);
	assert(guestnet_pcap_close(&device.capture) == 0);
	assert(guestnet_pcap_close(&guest.capture) == 0);
	assert(guestnet_pcap_close(&output.capture) == 0);
	puts(
		"Ethernet routing passed: Device 4, Guest 6, wire 3, no local "
		"reflection");
}

static int reject(void* context, const uint8_t* frame, size_t size,
				  uint64_t time_us) {
	(void)context;
	(void)frame;
	(void)size;
	(void)time_us;
	return 1;
}

static void load(const char* directory) {
	Ethernet ethernet;
	ethernet_init(&ethernet, base);
	Station guest = {0}, wire = {0};
	open_station(&guest, directory, "load-guest");
	open_station(&wire, directory, "load-wire");
	uint8_t frame[60];
	for (unsigned index = 0; index < ETHERNET_QUEUE + 3; index++) {
		make_frame(frame, guest_mac, sizeof(frame), (uint8_t)index);
		unsigned routes =
			ethernet_wire_receive(&ethernet, frame, sizeof(frame), index);
		assert(routes == (index < ETHERNET_QUEUE ? ETHERNET_GUEST : 0));
		assert((ethernet_guest_send(&ethernet, frame, sizeof(frame), index) ==
				0) == (index < ETHERNET_QUEUE));
	}
	const uint8_t broadcast[6] = {255, 255, 255, 255, 255, 255};
	make_frame(frame, broadcast, sizeof(frame), 15);
	assert(ethernet_wire_receive(&ethernet, frame, sizeof(frame), 15) ==
		   ETHERNET_DEVICE);
	assert(atomic_load(&ethernet.receive.dropped) == 4);
	assert(atomic_load(&ethernet.transmit.dropped) == 3);
	memset(frame, 0, sizeof(frame));
	assert(ethernet_guest_step(&ethernet, station_receive, &guest) ==
		   ETHERNET_QUEUE);
	assert(ethernet_wire_step(&ethernet, station_receive, &wire) ==
		   ETHERNET_QUEUE);
	assert(ethernet_guest_step(&ethernet, station_receive, &guest) == 0);
	for (unsigned index = 0; index < ETHERNET_QUEUE; index++) {
		make_frame(frame, guest_mac, sizeof(frame), (uint8_t)index);
		assert_packet(&guest, index, frame, sizeof(frame), index);
		assert_packet(&wire, index, frame, sizeof(frame), index);
	}
	make_frame(frame, guest_mac, sizeof(frame), 16);
	assert(ethernet_wire_receive(&ethernet, frame, sizeof(frame), 16) ==
		   ETHERNET_GUEST);
	assert(ethernet_guest_send(&ethernet, frame, sizeof(frame), 16) == 0);
	assert(ethernet_guest_step(&ethernet, reject, NULL) == 1);
	assert(ethernet_wire_step(&ethernet, reject, NULL) == 1);
	assert(atomic_load(&ethernet.receive.failed) == 1);
	assert(atomic_load(&ethernet.transmit.failed) == 1);
	assert(guestnet_pcap_close(&guest.capture) == 0);
	assert(guestnet_pcap_close(&wire.capture) == 0);
	puts(
		"Ethernet load passed: capacity 8, newest drops RX 4/TX 3, FIFO "
		"retained, errors counted");
}

typedef struct {
	Ethernet ethernet;
	Station input;
	Station output;
	Station device;
	Station guest;
	GuestNetPeer remote;
	GuestNet port;
} PeerWire;

static int peer_input(void* context, const uint8_t* frame, size_t size,
					  uint64_t time_us) {
	PeerWire* wire = context;
	unsigned routes =
		ethernet_wire_receive(&wire->ethernet, frame, size, time_us);
	if (routes & ETHERNET_DEVICE) {
		return station_receive(&wire->device, frame, size, time_us);
	}
	return 0;
}

static int peer_output(void* context, const uint8_t* frame, size_t size,
					   uint64_t time_us) {
	PeerWire* wire = context;
	assert(station_receive(&wire->output, frame, size, time_us) == 0);
	return guestnet_peer_send(&wire->remote, frame, size, time_us);
}

static void stations(const char* directory) {
	PeerWire wire = {0};
	ethernet_init(&wire.ethernet, base);
	open_station(&wire.input, directory, "stations-wire-input");
	open_station(&wire.output, directory, "stations-wire-output");
	open_station(&wire.device, directory, "stations-device");
	open_station(&wire.guest, directory, "stations-guest");
	wire.port = (GuestNet){.receive = peer_input,
						   .guest = &wire,
						   .capture = guestnet_pcap_write,
						   .capture_context = &wire.input.capture};
	guestnet_peer_init(&wire.remote, &wire.port, 0);
	for (unsigned index = 0; index < 2; index++) {
		const uint8_t* mac = index == 0 ? base : guest_mac;
		uint8_t arp[60] = {0};
		memset(arp, 255, 6);
		memcpy(arp + 6, mac, 6);
		arp[12] = 8;
		arp[13] = 6;
		arp[15] = 1;
		arp[16] = 8;
		arp[18] = 6;
		arp[19] = 4;
		arp[21] = 1;
		memcpy(arp + 22, mac, 6);
		const uint8_t address[4] = {10, 0, 2, (uint8_t)(10 + index)};
		const uint8_t gateway[4] = {10, 0, 2, 2};
		memcpy(arp + 28, address, 4);
		memcpy(arp + 38, gateway, 4);
		memcpy(wire.port.mac, mac, 6);
		uint64_t time_us = 10000U + 2000U * index;
		if (index == 0) {
			assert(peer_output(&wire, arp, sizeof(arp), time_us) == 0);
		} else {
			assert(ethernet_guest_send(&wire.ethernet, arp, sizeof(arp),
									   time_us) == 0);
			assert(ethernet_wire_step(&wire.ethernet, peer_output, &wire) == 1);
		}
		assert(guestnet_peer_step(&wire.remote, time_us + 999) == 0);
		assert(wire.device.count == index && wire.guest.count == 0);
		assert(guestnet_peer_step(&wire.remote, time_us + 1000) == 0);
		assert(wire.device.count == 1 && wire.guest.count == 0);
		assert(ethernet_guest_step(&wire.ethernet, station_receive,
								   &wire.guest) == index);
	}
	assert(wire.device.count == 1 && wire.guest.count == 1 &&
		   wire.output.count == 2);
	assert(memcmp(wire.device.packets[0].bytes, base, 6) == 0);
	assert(memcmp(wire.guest.packets[0].bytes, guest_mac, 6) == 0);
	assert(guestnet_pcap_close(&wire.input.capture) == 0);
	assert(guestnet_pcap_close(&wire.output.capture) == 0);
	assert(guestnet_pcap_close(&wire.device.capture) == 0);
	assert(guestnet_pcap_close(&wire.guest.capture) == 0);
	puts(
		"Ethernet stations passed: independent Device and Guest ARP exchanges "
		"through deterministic peer");
}

enum { CONCURRENT_FRAMES = 50000 };

typedef struct {
	Ethernet* ethernet;
	atomic_bool done;
	bool transmit;
	unsigned count;
	uint64_t previous;
} Concurrent;

static void* produce(void* context) {
	Concurrent* stream = context;
	uint8_t frame[60];
	for (unsigned index = 1; index <= CONCURRENT_FRAMES; index++) {
		make_frame(frame, guest_mac, sizeof(frame), (uint8_t)index);
		if (stream->transmit) {
			(void)ethernet_guest_send(stream->ethernet, frame, sizeof(frame),
									  index);
		} else {
			(void)ethernet_wire_receive(stream->ethernet, frame, sizeof(frame),
										index);
		}
	}
	atomic_store_explicit(&stream->done, true, memory_order_release);
	return NULL;
}

static int consume(void* context, const uint8_t* frame, size_t size,
				   uint64_t time_us) {
	Concurrent* stream = context;
	uint8_t expected[60];
	make_frame(expected, guest_mac, sizeof(expected), (uint8_t)time_us);
	assert(size == sizeof(expected));
	assert(memcmp(frame, expected, size) == 0);
	assert(time_us > stream->previous && time_us <= CONCURRENT_FRAMES);
	stream->previous = time_us;
	stream->count++;
	return 0;
}

static void concurrent(void) {
	Ethernet ethernet;
	ethernet_init(&ethernet, base);
	Concurrent rx = {.ethernet = &ethernet},
			   tx = {.ethernet = &ethernet, .transmit = true};
	atomic_init(&rx.done, false);
	atomic_init(&tx.done, false);
	pthread_t receive, transmit;
	assert(pthread_create(&receive, NULL, produce, &rx) == 0);
	assert(pthread_create(&transmit, NULL, produce, &tx) == 0);
	for (;;) {
		bool done = atomic_load_explicit(&rx.done, memory_order_acquire) &&
					atomic_load_explicit(&tx.done, memory_order_acquire);
		unsigned received = ethernet_guest_step(&ethernet, consume, &rx);
		unsigned sent = ethernet_wire_step(&ethernet, consume, &tx);
		if (done && received == 0 && sent == 0) {
			break;
		}
		sched_yield();
	}
	assert(pthread_join(receive, NULL) == 0);
	assert(pthread_join(transmit, NULL) == 0);
	assert(rx.count > 0 && tx.count > 0);
	assert(rx.count + atomic_load(&ethernet.receive.dropped) ==
		   CONCURRENT_FRAMES);
	assert(tx.count + atomic_load(&ethernet.transmit.dropped) ==
		   CONCURRENT_FRAMES);
	assert(atomic_load(&ethernet.receive.failed) == 0);
	assert(atomic_load(&ethernet.transmit.failed) == 0);
	puts(
		"Ethernet concurrency passed: 50000 frames in each direction, order, "
		"bytes and accounting");
}

int main(int argc, char** argv) {
	if (argc != 2) {
		return 2;
	}
	routing(argv[1]);
	stations(argv[1]);
	load(argv[1]);
	concurrent();
	return 0;
}
