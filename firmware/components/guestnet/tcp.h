#ifndef ESP386DX_GUESTNET_TCP_H
#define ESP386DX_GUESTNET_TCP_H

#include <stddef.h>
#include <stdint.h>

enum {
	GUESTNET_TCP_SLOTS = 4,
	GUESTNET_TCP_BUFFER = 8192,
	GUESTNET_TCP_WINDOW = 8192,
	GUESTNET_TCP_RETRANSMIT_US = 1000000
};

enum { GUESTNET_STREAM_END = -1, GUESTNET_STREAM_ABORT = -2 };

typedef struct {
	int (*open)(void* context, unsigned slot);
	int (*write)(void* context, unsigned slot, const uint8_t* data,
				 size_t size);
	long (*read)(void* context, unsigned slot, uint8_t* data, size_t size,
				 uint64_t time_us);
	void (*close)(void* context, unsigned slot);
	void* context;
} GuestNetStream;

typedef enum { TCP_FREE, TCP_SYN_RECEIVED, TCP_OPEN } GuestNetTcpState;

typedef struct {
	GuestNetTcpState state;
	uint8_t guest_mac[6];
	uint8_t guest_ip[4];
	uint16_t guest_port;
	uint32_t snd_una;
	uint32_t snd_nxt;
	uint32_t rcv_nxt;
	uint16_t snd_wnd;
	uint16_t mss;
	uint8_t pending[GUESTNET_TCP_BUFFER];
	size_t pending_size;
	int service_done;
	int fin_sent;
	int fin_received;
	uint64_t sent_us;
} GuestNetTcpConnection;

typedef struct {
	uint8_t ip[4];
	uint8_t mac[6];
	uint16_t port;
	uint16_t identification;
	uint32_t next_iss;
	GuestNetStream stream;
	GuestNetTcpConnection slot[GUESTNET_TCP_SLOTS];
} GuestNetTcp;

void guestnet_tcp_init(GuestNetTcp* tcp, const uint8_t ip[4],
					   const uint8_t mac[6], uint16_t port,
					   const GuestNetStream* stream);
size_t guestnet_tcp_receive(GuestNetTcp* tcp, const uint8_t* frame, size_t size,
							uint8_t* reply, uint64_t time_us);
size_t guestnet_tcp_step(GuestNetTcp* tcp, uint8_t* frame, uint64_t time_us);

#endif
