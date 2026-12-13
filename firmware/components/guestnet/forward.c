#include "forward.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int guestnet_forward_init(GuestNetForward* forward, const char* address) {
	memset(forward, 0, sizeof(*forward));
	for (unsigned i = 0; i < GUESTNET_TCP_SLOTS; i++) {
		forward->socket[i] = -1;
	}
	const char* colon = strrchr(address, ':');
	char* end = NULL;
	unsigned long port = colon ? strtoul(colon + 1, &end, 10) : 0;
	size_t length = colon ? (size_t)(colon - address) : 0;
	struct in_addr ignored;
	if (!colon || *end != '\0' || port == 0 || port > 65535 ||
		length >= sizeof(forward->host)) {
		return -1;
	}
	memcpy(forward->host, address, length);
	forward->host[length] = '\0';
	forward->port = (uint16_t)port;
	return inet_pton(AF_INET, forward->host, &ignored) == 1 ? 0 : -1;
}

static int open_slot(void* context, unsigned slot) {
	GuestNetForward* forward = context;
	struct sockaddr_in target = {.sin_family = AF_INET,
								 .sin_port = htons(forward->port)};
	(void)inet_pton(AF_INET, forward->host, &target.sin_addr);
	int fd = socket(AF_INET, SOCK_STREAM, 0);
	if (fd < 0) {
		return -1;
	}
	(void)fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
	int result = connect(fd, (struct sockaddr*)&target, sizeof(target));
	if (result != 0 && errno == EINPROGRESS) {
		struct pollfd wait = {.fd = fd, .events = POLLOUT};
		int error = 0;
		socklen_t size = sizeof(error);
		result =
			poll(&wait, 1, GUESTNET_FORWARD_CONNECT_MS) == 1 &&
					getsockopt(fd, SOL_SOCKET, SO_ERROR, &error, &size) == 0 &&
					error == 0
				? 0
				: -1;
	}
	if (result != 0) {
		close(fd);
		return -1;
	}
	forward->socket[slot] = fd;
	return 0;
}

static int write_slot(void* context, unsigned slot, const uint8_t* data,
					  size_t size) {
	GuestNetForward* forward = context;
	int fd = forward->socket[slot];
	if (size == 0) {
		(void)shutdown(fd, SHUT_WR);
		return 0;
	}
	while (size) {
		ssize_t sent = send(fd, data, size, 0);
		if (sent < 0 && errno == EAGAIN) {
			struct pollfd wait = {.fd = fd, .events = POLLOUT};
			if (poll(&wait, 1, GUESTNET_FORWARD_CONNECT_MS) != 1) {
				return -1;
			}
			continue;
		}
		if (sent <= 0) {
			return -1;
		}
		data += sent;
		size -= (size_t)sent;
	}
	return 0;
}

static long read_slot(void* context, unsigned slot, uint8_t* data, size_t size,
					  uint64_t time_us) {
	GuestNetForward* forward = context;
	(void)time_us;
	ssize_t got = recv(forward->socket[slot], data, size, 0);
	if (got > 0) {
		return (long)got;
	}
	if (got == 0) {
		return GUESTNET_STREAM_END;
	}
	return errno == EAGAIN ? 0 : GUESTNET_STREAM_ABORT;
}

static void close_slot(void* context, unsigned slot) {
	GuestNetForward* forward = context;
	if (forward->socket[slot] >= 0) {
		close(forward->socket[slot]);
		forward->socket[slot] = -1;
	}
}

GuestNetStream guestnet_forward_stream(GuestNetForward* forward) {
	return (GuestNetStream){.open = open_slot,
							.write = write_slot,
							.read = read_slot,
							.close = close_slot,
							.context = forward};
}
