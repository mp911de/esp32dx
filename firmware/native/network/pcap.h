#ifndef ESP386DX_GUESTNET_PCAP_H
#define ESP386DX_GUESTNET_PCAP_H

#include <stdio.h>

#include "guest-port.h"

typedef struct {
	FILE* file;
	int failed;
} GuestNetPcap;

int guestnet_pcap_open(GuestNetPcap* capture, const char* path);
int guestnet_pcap_write(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us);
int guestnet_pcap_close(GuestNetPcap* capture);

#endif
