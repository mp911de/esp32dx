#include "bridge.h"

#include <string.h>

#include "offline.h"

_Static_assert(ATOMIC_INT_LOCK_FREE == 2,
			   "Ethernet queues require lock-free counters");

static void queue_init(BridgeQueue* queue) {
	atomic_init(&queue->head, 0);
	atomic_init(&queue->tail, 0);
	atomic_init(&queue->dropped, 0);
	atomic_init(&queue->failed, 0);
}

void bridge_init(Bridge* bridge, const uint8_t base_mac[6]) {
	memcpy(bridge->device_mac, base_mac, 6);
	guest_port_derive_mac(base_mac, bridge->guest_mac);
	queue_init(&bridge->receive);
	queue_init(&bridge->transmit);
	bridge->answer.size = 0;
	atomic_init(&bridge->link, false);
	atomic_init(&bridge->invalid, 0);
	atomic_init(&bridge->filtered, 0);
}

static bool validate_frame(Bridge* bridge, const uint8_t* frame, size_t size) {
	if (frame == NULL || size < 14 || size > BRIDGE_FRAME_MAX) {
		atomic_fetch_add_explicit(&bridge->invalid, 1, memory_order_relaxed);
		return false;
	}
	return true;
}

static int enqueue_frame(BridgeQueue* queue, const uint8_t* frame, size_t size,
						 uint64_t time_us) {
	const unsigned head =
		atomic_load_explicit(&queue->head, memory_order_relaxed);
	const unsigned tail =
		atomic_load_explicit(&queue->tail, memory_order_acquire);
	if (head - tail == BRIDGE_QUEUE) {
		atomic_fetch_add_explicit(&queue->dropped, 1, memory_order_relaxed);
		return 1;
	}
	BridgePacket* packet = &queue->packets[head % BRIDGE_QUEUE];
	memcpy(packet->bytes, frame, size);
	packet->size = size;
	packet->time_us = time_us;
	atomic_store_explicit(&queue->head, head + 1, memory_order_release);
	return 0;
}

unsigned bridge_wire_receive(Bridge* bridge, const uint8_t* frame, size_t size,
							 uint64_t time_us) {
	if (!validate_frame(bridge, frame, size)) {
		return 0;
	}
	const bool group = (frame[0] & 1U) != 0;
	const bool device = group || memcmp(frame, bridge->device_mac, 6) == 0;
	const bool guest = group || memcmp(frame, bridge->guest_mac, 6) == 0;
	unsigned routes = device ? BRIDGE_DEVICE : 0;
	if (guest && enqueue_frame(&bridge->receive, frame, size, time_us) == 0) {
		routes |= BRIDGE_GUEST;
	}
	if (!device && !guest) {
		atomic_fetch_add_explicit(&bridge->filtered, 1, memory_order_relaxed);
	}
	return routes;
}

int bridge_guest_send(void* context, const uint8_t* frame, size_t size,
					  uint64_t time_us) {
	Bridge* bridge = context;
	if (!validate_frame(bridge, frame, size)) {
		return -1;
	}
	return offline_answer(bridge, frame, size)
			   ? 0
			   : enqueue_frame(&bridge->transmit, frame, size, time_us);
}

static unsigned drain_queue(BridgeQueue* queue, BridgeFrame deliver,
							void* context) {
	if (deliver == NULL) {
		return 0;
	}
	unsigned tail = atomic_load_explicit(&queue->tail, memory_order_relaxed);
	const unsigned head =
		atomic_load_explicit(&queue->head, memory_order_acquire);
	const unsigned count = head - tail;
	while (tail != head) {
		const BridgePacket* packet = &queue->packets[tail % BRIDGE_QUEUE];
		if (deliver(context, packet->bytes, packet->size, packet->time_us) !=
			0) {
			atomic_fetch_add_explicit(&queue->failed, 1, memory_order_relaxed);
		}
		tail++;
		atomic_store_explicit(&queue->tail, tail, memory_order_release);
	}
	return count;
}

unsigned bridge_deliver_to_guest(Bridge* bridge, BridgeFrame receive,
								 void* context) {
	unsigned count = 0;
	if (bridge->answer.size != 0 && receive != NULL) {
		(void)receive(context, bridge->answer.bytes, bridge->answer.size, 0);
		bridge->answer.size = 0;
		count = 1;
	}
	return count + drain_queue(&bridge->receive, receive, context);
}

unsigned bridge_transmit_to_wire(Bridge* bridge, BridgeFrame send,
								 void* context) {
	return drain_queue(&bridge->transmit, send, context);
}
