#include "machine-internal.h"

static int network_receive(void* context, const uint8_t* frame, size_t size,
						   uint64_t time_us) {
	(void)time_us;
	Machine* machine = context;
	return ne2000_input(machine->pc->ne2000, frame, (int)size) ? 0 : 1;
}

static void network_send(void* context, const uint8_t* frame, int size) {
	Machine* machine = context;
	guest_port_transmit(&machine->network, frame, (size_t)size,
						machine_clock_us());
}

GuestPort* machine_network_port(Machine* machine, BridgeFrame send,
								void* context, const uint8_t base_mac[6]) {
	GuestPort* network = &machine->network;
	*network = (GuestPort){.send = send, .link = context, .guest = machine};
	guest_port_derive_mac(base_mac, network->mac);
	network->receive = network_receive;
	ne2000_attach(machine->pc->ne2000, network->mac, machine, network_send);
	return network;
}
