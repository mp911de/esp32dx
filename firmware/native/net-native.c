#include "net-native.h"

#include <stdio.h>
#include <string.h>

#include "claude-gateway.h"

int net_native_options(NativeNetwork* network, int* argc, char** argv) {
	*network = (NativeNetwork){0};
	if (*argc % 2 == 0) {
		return 2;
	}
	int output = 1;
	for (int i = 1; i < *argc; i += 2) {
		if (strcmp(argv[i], "--network") == 0 ||
			strcmp(argv[i], "--pcap") == 0) {
			if (strcmp(argv[i], "--network") == 0) {
				network->mode = argv[i + 1];
			} else {
				network->path = argv[i + 1];
			}
		} else {
			argv[output++] = argv[i];
			argv[output++] = argv[i + 1];
		}
	}
	*argc = output;
	argv[output] = NULL;
	if ((!network->mode && network->path) ||
		(network->mode && strcmp(network->mode, "peer") != 0 &&
		 strcmp(network->mode, "nolease") != 0 &&
		 strcmp(network->mode, "gateway") != 0 &&
		 strcmp(network->mode, "silent") != 0 &&
		 strcmp(network->mode, "ethernet") != 0)) {
		fprintf(
			stderr,
			"Network options: --network peer|silent|nolease|gateway|ethernet "
			"[--pcap FILE]\n");
		return 2;
	}
	if (network->path && guestnet_pcap_open(&network->capture, network->path)) {
		return 2;
	}
	return 0;
}

static int wire_receive(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us) {
	NativeNetwork* network = context;
	(void)ethernet_wire_receive(&network->ethernet, frame, size, time_us);
	return 0;
}

static int guest_receive(void* context, const uint8_t* frame, size_t size,
						 uint64_t time_us) {
	NativeNetwork* network = context;
	return guestnet_receive(network->network, frame, size, time_us);
}

void net_native_attach(NativeNetwork* network, Machine* machine) {
	if (!network->mode) {
		return;
	}
	const uint8_t base[6] = {0x24, 0x6f, 0x28, 0, 0, 1};
	network->multiplexed = strncmp(network->mode, "ethernet", 8) == 0;
	if (network->multiplexed) {
		ethernet_init(&network->ethernet, base);
		network->network = machine_network_port(machine, ethernet_guest_send,
												&network->ethernet, base);
		network->wire = (GuestNet){.receive = wire_receive, .guest = network};
		memcpy(network->wire.mac, network->network->mac, 6);
	} else {
		network->network = machine_network_port(machine, guestnet_peer_send,
												&network->peer, base);
	}
	if (network->path) {
		network->network->capture = guestnet_pcap_write;
		network->network->capture_context = &network->capture;
	}
	guestnet_peer_init(&network->peer,
					   network->multiplexed ? &network->wire : network->network,
					   strcmp(network->mode, "silent") == 0);
	network->peer.no_lease = strcmp(network->mode, "nolease") == 0;
	if (strcmp(network->mode, "gateway") == 0) {
		static ClaudeGateway gateway;
		static GuestNetTcp tcp;
		const GuestNetStream stream = claude_gateway_stream(&gateway);
		guestnet_peer_serve(&network->peer, &tcp, CLAUDE_GATEWAY_PORT, &stream);
	}
}

int net_native_step(NativeNetwork* network) {
	if (network->mode) {
		if (network->multiplexed) {
			(void)ethernet_wire_step(&network->ethernet, guestnet_peer_send,
									 &network->peer);
		}
		network->failed |=
			guestnet_peer_step(&network->peer, machine_clock_us());
		if (network->multiplexed) {
			(void)ethernet_guest_step(&network->ethernet, guest_receive,
									  network);
		}
	}
	return network->failed;
}

int net_native_close(NativeNetwork* network) {
	if (network->multiplexed) {
		network->failed |= atomic_load(&network->ethernet.transmit.failed) != 0;
	}
	return guestnet_pcap_close(&network->capture) || network->failed;
}
