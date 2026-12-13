#ifndef ESP386DX_CLAUDE_GATEWAY_H
#define ESP386DX_CLAUDE_GATEWAY_H

#include "tcp.h"

enum { CLAUDE_GATEWAY_PORT = 8080, CLAUDE_GATEWAY_MAX = 65536 };

typedef struct {
	char request[CLAUDE_GATEWAY_MAX];
	size_t size;
	char reply[CLAUDE_GATEWAY_MAX];
	size_t reply_size;
	size_t offset;
	int ready;
} ClaudeGatewaySlot;

typedef struct {
	ClaudeGatewaySlot slot[GUESTNET_TCP_SLOTS];
} ClaudeGateway;

GuestNetStream claude_gateway_stream(ClaudeGateway* gateway);

#endif
