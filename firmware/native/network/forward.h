#ifndef ESP386DX_GUESTNET_FORWARD_H
#define ESP386DX_GUESTNET_FORWARD_H

#include <netinet/in.h>

#include "tcp.h"

enum { GUESTNET_FORWARD_CONNECT_MS = 3000 };

typedef struct {
	struct sockaddr_in target;
	int socket[GUESTNET_TCP_SLOTS];
} GuestNetForward;

int guestnet_forward_init(GuestNetForward* forward, const char* address);
GuestNetStream guestnet_forward_stream(GuestNetForward* forward);

#endif
