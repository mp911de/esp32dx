#include "gateway.h"

#include <string.h>
#include <winsock.h>

#include "http.h"
#include "store.h"

enum { CONNECT_SECONDS = 15, REPLY_SECONDS = 120 };

typedef int(PASCAL FAR* StartupCall)(WORD, LPWSADATA);
typedef int(PASCAL FAR* CleanupCall)(void);
typedef SOCKET(PASCAL FAR* SocketCall)(int, int, int);
typedef int(PASCAL FAR* ConnectCall)(SOCKET, const struct sockaddr FAR*, int);
typedef int(PASCAL FAR* SendCall)(SOCKET, const char FAR*, int, int);
typedef int(PASCAL FAR* RecvCall)(SOCKET, char FAR*, int, int);
typedef int(PASCAL FAR* CloseCall)(SOCKET);
typedef int(PASCAL FAR* SelectCall)(SOCKET, HWND, unsigned, long);
typedef int(PASCAL FAR* ErrorCall)(void);

typedef enum { NET_IDLE, NET_CONNECTING, NET_SENDING, NET_WAITING } NetState;

static struct {
	NetState state;
	HINSTANCE library;
	StartupCall startup;
	CleanupCall cleanup;
	SocketCall socket;
	ConnectCall connect;
	SendCall send;
	RecvCall recv;
	CloseCall close;
	SelectCall select;
	ErrorCall error;
	SOCKET handle;
	unsigned seconds;
	unsigned sent;
	unsigned size;
	unsigned received;
	HWND window;
	void (*notify)(GatewayEvent, const char*, const Reply*);
} net;

static Reply reply;
static char request[REQUEST_HEAD_MAX + CHAT_JSON_MAX];
static char response[RESPONSE_MAX + 1];

static void net_stop(void) {
	if (net.state != NET_IDLE) {
		KillTimer(net.window, TIMER_NET);
		net.close(net.handle);
		net.state = NET_IDLE;
	}
}

static void net_fail(const char* sentence) {
	net_stop();
	net.notify(GATEWAY_FAILURE, sentence, NULL);
}

static const char* winsock_load(void) {
	HINSTANCE library;
	WSADATA data;
	UINT mode;
	if (net.library) {
		return NULL;
	}
	mode = SetErrorMode(SEM_NOOPENFILEERRORBOX);
	library = LoadLibrary("WINSOCK.DLL");
	SetErrorMode(mode);
	if ((UINT)library < HINSTANCE_ERROR) {
		return "WINSOCK.DLL fehlt. Ist TCP/IP installiert?";
	}
	net.startup = (StartupCall)GetProcAddress(library, MAKEINTRESOURCE(115));
	net.cleanup = (CleanupCall)GetProcAddress(library, MAKEINTRESOURCE(116));
	net.socket = (SocketCall)GetProcAddress(library, MAKEINTRESOURCE(23));
	net.connect = (ConnectCall)GetProcAddress(library, MAKEINTRESOURCE(4));
	net.send = (SendCall)GetProcAddress(library, MAKEINTRESOURCE(19));
	net.recv = (RecvCall)GetProcAddress(library, MAKEINTRESOURCE(16));
	net.close = (CloseCall)GetProcAddress(library, MAKEINTRESOURCE(3));
	net.select = (SelectCall)GetProcAddress(library, MAKEINTRESOURCE(101));
	net.error = (ErrorCall)GetProcAddress(library, MAKEINTRESOURCE(111));
	if (!net.startup || !net.cleanup || !net.socket || !net.connect ||
		!net.send || !net.recv || !net.close || !net.select || !net.error) {
		FreeLibrary(library);
		return "WINSOCK.DLL ist unbrauchbar.";
	}
	if (net.startup(0x0101, &data) != 0) {
		FreeLibrary(library);
		return "Winsock startet nicht.";
	}
	net.library = library;
	return NULL;
}

void gateway_start(HWND window, const Chat* chat,
				   void (*notify)(GatewayEvent, const char*, const Reply*)) {
	char host[65];
	unsigned char address[4];
	struct sockaddr_in gateway;
	unsigned port;
	const char* failure = winsock_load();
	net.window = window;
	net.notify = notify;
	if (failure) {
		net_fail(failure);
		return;
	}
	port = store_gateway(host, sizeof host);
	if (host[0] == '\0') {
		net_fail("In CLAUDE.INI fehlt der Host des Gateways.");
		return;
	}
	if (chat_address(host, address) || port == 0) {
		net_fail("Host oder Port in CLAUDE.INI ist ung\xfcltig.");
		return;
	}
	net.handle = net.socket(AF_INET, SOCK_STREAM, 0);
	if (net.handle == INVALID_SOCKET) {
		net_fail("Winsock hat keine Verbindung frei.");
		return;
	}
	net.size = chat_request(request, host, port, chat);
	net.sent = 0;
	net.received = 0;
	net.seconds = 0;
	net.state = NET_CONNECTING;
	if (!SetTimer(window, TIMER_NET, 1000, NULL)) {
		net_fail("Windows kann den Timer nicht starten.");
		return;
	}
	notify(GATEWAY_PROGRESS, "Verbinde...", NULL);
	memset(&gateway, 0, sizeof gateway);
	gateway.sin_family = AF_INET;
	gateway.sin_port = (u_short)(port >> 8 | (port & 0xff) << 8);
	memcpy(&gateway.sin_addr, address, 4);
	if (net.select(net.handle, window, WM_SOCKET,
				   FD_CONNECT | FD_WRITE | FD_READ | FD_CLOSE) != 0 ||
		(net.connect(net.handle, (struct sockaddr FAR*)&gateway,
					 sizeof gateway) != 0 &&
		 net.error() != WSAEWOULDBLOCK)) {
		net_fail("Gateway nicht erreichbar.");
	}
}

static void net_pump_send(void) {
	while (net.sent < net.size) {
		int part = net.send(
			net.handle, request + net.sent,
			(int)(net.size - net.sent > 4096 ? 4096 : net.size - net.sent), 0);
		if (part == SOCKET_ERROR) {
			if (net.error() != WSAEWOULDBLOCK) {
				net_fail("Die Verbindung zum Gateway brach ab.");
			}
			return;
		}
		net.sent += (unsigned)part;
	}
	net.state = NET_WAITING;
	net.seconds = 0;
	net.notify(GATEWAY_PROGRESS, "Claude denkt...", NULL);
}

static int net_pump_receive(void) {
	for (;;) {
		int part;
		if (net.received > RESPONSE_MAX) {
			net_fail("Die Antwort ist zu gro\xdf.");
			return -1;
		}
		part = net.recv(net.handle, response + net.received,
						(int)(RESPONSE_MAX + 1 - net.received), 0);
		if (part == 0 ||
			(part == SOCKET_ERROR && net.error() == WSAEWOULDBLOCK)) {
			return 0;
		}
		if (part == SOCKET_ERROR) {
			net_fail("Die Verbindung zum Gateway brach ab.");
			return -1;
		}
		net.received += (unsigned)part;
	}
}

static void net_finish(void) {
	if (net_pump_receive() != 0) {
		return;
	}
	net_stop();
	chat_reply(&reply, response, net.received);
	net.notify(GATEWAY_REPLY, NULL, &reply);
}

void gateway_event(WPARAM socket, LPARAM l) {
	if (net.state == NET_IDLE || (SOCKET)socket != net.handle) {
		return;
	}
	switch (WSAGETSELECTEVENT(l)) {
		case FD_CONNECT:
			if (WSAGETSELECTERROR(l)) {
				net_fail("Gateway nicht erreichbar.");
				return;
			}
			net.state = NET_SENDING;
			net.seconds = 0;
			net.notify(GATEWAY_PROGRESS, "Sende...", NULL);
			net_pump_send();
			break;
		case FD_WRITE:
			if (net.state == NET_SENDING) {
				net_pump_send();
			}
			break;
		case FD_READ:
			net_pump_receive();
			break;
		case FD_CLOSE:
			net_finish();
			break;
	}
}

void gateway_tick(void) {
	net.seconds++;
	if (net.state == NET_CONNECTING && net.seconds >= CONNECT_SECONDS) {
		net_fail("Gateway nicht erreichbar.");
	} else if (net.state != NET_IDLE && net.seconds >= REPLY_SECONDS) {
		net_fail("Keine Antwort vom Gateway (Zeit\xfc" "berschreitung).");
	}
}

void gateway_close(void) {
	net_stop();
	if (net.library) {
		net.cleanup();
		FreeLibrary(net.library);
	}
}
