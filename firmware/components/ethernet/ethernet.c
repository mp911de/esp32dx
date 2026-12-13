#include "ethernet.h"

#include <string.h>

_Static_assert(ATOMIC_INT_LOCK_FREE == 2,
			   "Ethernet queues require lock-free counters");

static void queue_init(EthernetQueue* queue) {
	atomic_init(&queue->head, 0);
	atomic_init(&queue->tail, 0);
	atomic_init(&queue->dropped, 0);
	atomic_init(&queue->failed, 0);
}

void ethernet_init(Ethernet* ethernet, const uint8_t base_mac[6]) {
	memcpy(ethernet->device_mac, base_mac, 6);
	guestnet_mac(base_mac, ethernet->guest_mac);
	queue_init(&ethernet->receive);
	queue_init(&ethernet->transmit);
	atomic_init(&ethernet->invalid, 0);
	atomic_init(&ethernet->filtered, 0);
}

static bool valid(Ethernet* ethernet, const uint8_t* frame, size_t size) {
	if (frame == NULL || size < 14 || size > GUESTNET_FRAME_MAX) {
		atomic_fetch_add_explicit(&ethernet->invalid, 1, memory_order_relaxed);
		return false;
	}
	return true;
}

static int enqueue(EthernetQueue* queue, const uint8_t* frame, size_t size,
				   uint64_t time_us) {
	const unsigned head =
		atomic_load_explicit(&queue->head, memory_order_relaxed);
	const unsigned tail =
		atomic_load_explicit(&queue->tail, memory_order_acquire);
	if (head - tail == ETHERNET_QUEUE) {
		atomic_fetch_add_explicit(&queue->dropped, 1, memory_order_relaxed);
		return 1;
	}
	EthernetPacket* packet = &queue->packets[head % ETHERNET_QUEUE];
	memcpy(packet->bytes, frame, size);
	packet->size = size;
	packet->time_us = time_us;
	atomic_store_explicit(&queue->head, head + 1, memory_order_release);
	return 0;
}

unsigned ethernet_wire_receive(Ethernet* ethernet, const uint8_t* frame,
							   size_t size, uint64_t time_us) {
	if (!valid(ethernet, frame, size)) {
		return 0;
	}
	const bool group = (frame[0] & 1U) != 0;
	unsigned routes = 0;
	if (group || memcmp(frame, ethernet->device_mac, 6) == 0) {
		routes |= ETHERNET_DEVICE;
	}
	if (group || memcmp(frame, ethernet->guest_mac, 6) == 0) {
		if (enqueue(&ethernet->receive, frame, size, time_us) == 0) {
			routes |= ETHERNET_GUEST;
		}
	}
	if (!group && memcmp(frame, ethernet->device_mac, 6) != 0 &&
		memcmp(frame, ethernet->guest_mac, 6) != 0) {
		atomic_fetch_add_explicit(&ethernet->filtered, 1, memory_order_relaxed);
	}
	return routes;
}

int ethernet_guest_send(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us) {
	Ethernet* ethernet = context;
	return valid(ethernet, frame, size)
			   ? enqueue(&ethernet->transmit, frame, size, time_us)
			   : -1;
}

static unsigned drain(EthernetQueue* queue, GuestNetFrame deliver,
					  void* context) {
	if (deliver == NULL) {
		return 0;
	}
	unsigned tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
	const unsigned head =
		atomic_load_explicit(&queue->head, memory_order_acquire);
	const unsigned count = head - tail;
	while (tail != head) {
		const EthernetPacket* packet = &queue->packets[tail % ETHERNET_QUEUE];
		if (deliver(context, packet->bytes, packet->size, packet->time_us) !=
			0) {
			atomic_fetch_add_explicit(&queue->failed, 1, memory_order_relaxed);
		}
		tail++;
		atomic_store_explicit(&queue->tail, tail, memory_order_release);
	}
	return count;
}

unsigned ethernet_guest_step(Ethernet* ethernet, GuestNetFrame receive,
							 void* context) {
	return drain(&ethernet->receive, receive, context);
}

unsigned ethernet_wire_step(Ethernet* ethernet, GuestNetFrame send,
							void* context) {
	return drain(&ethernet->transmit, send, context);
}
