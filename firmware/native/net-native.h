#ifndef ESP386DX_NET_NATIVE_H
#define ESP386DX_NET_NATIVE_H

#include "ethernet.h"
#include "guestnet.h"
#include "machine.h"
#include "pcap.h"
#include "peer.h"

typedef struct {
	GuestNet* network;
	GuestNet wire;
	Ethernet ethernet;
	GuestNetPeer peer;
	GuestNetPcap capture;
	const char* mode;
	const char* path;
	int failed;
	int multiplexed;
} NativeNetwork;

int net_native_options(NativeNetwork* network, int* argc, char** argv);
void net_native_attach(NativeNetwork* network, Machine* machine);
int net_native_step(NativeNetwork* network);
int net_native_close(NativeNetwork* network);

#endif
