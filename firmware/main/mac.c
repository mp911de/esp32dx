#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

#include "budget.h"
#include "debug-console.h"
#include "dummy.h"
#include "esp_log.h"
#include "ethernet.h"
#include "forward.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "guest.h"
#include "input.h"
#include "mac-starve.h"
#include "machine.h"
#include "peer.h"
#include "priority.h"
#include "radio.h"
#include "service.h"
#include "storage.h"

enum { PORT = 8386, GATEWAY_PORT = 8080 };

static Ethernet ethernet;
static GuestNet wire;
static GuestNetPeer peer;
static GuestNetTcp tcp;
static GuestNetForward forward;
static const char* gateway;
static ServiceConfig config = {.port = PORT};

extern const uint8_t _binary_bios_bin_start[] __asm__("_binary_bios_bin_start");
extern const uint8_t _binary_bios_bin_end[] __asm__("_binary_bios_bin_end");
extern const uint8_t _binary_vgabios_bin_start[] __asm__(
	"_binary_vgabios_bin_start");
extern const uint8_t _binary_vgabios_bin_end[] __asm__(
	"_binary_vgabios_bin_end");

static void status(void* context) {
	(void)context;
	service_console_printf("%s", storage_status());
	service_console_printf(
		"Ethernet uses the simulated peer. Guest TCP to 10.0.2.2:%u goes to "
		"%s. Display and USB input use the Virtual console.",
		(unsigned)GATEWAY_PORT, gateway);
}

static int wire_receive(void* context, const uint8_t* frame, size_t size,
						uint64_t time_us) {
	(void)context;
	(void)ethernet_wire_receive(&ethernet, frame, size, time_us);
	return 0;
}

static void network_task(void* unused) {
	(void)unused;
	for (;;) {
		(void)ethernet_wire_step(&ethernet, guestnet_peer_send, &peer);
		(void)guestnet_peer_step(&peer, machine_clock_us());
		vTaskDelay(1);
	}
}

static void network_start(const uint8_t base_mac[6]) {
	const char* address = getenv("ESP386_GATEWAY");
	gateway = address != NULL ? address : "127.0.0.1:8080";
	ethernet_init(&ethernet, base_mac);
	wire = (GuestNet){.receive = wire_receive};
	memcpy(wire.mac, ethernet.guest_mac, 6);
	guestnet_peer_init(&peer, &wire, getenv("ESP386_PEER_SILENT") != NULL);
	if (guestnet_forward_init(&forward, gateway) == 0) {
		const GuestNetStream stream = guestnet_forward_stream(&forward);
		guestnet_peer_serve(&peer, &tcp, GATEWAY_PORT, &stream);
	} else {
		printf(
			"ESP386_GATEWAY must be IPv4:port, not %s. Guest TCP is refused.\n",
			gateway);
	}
	xTaskCreate(network_task, "network", 8192, NULL, PRIORITY_NETWORK, NULL);
}

static atomic_uint published;

static void address(char* url, size_t capacity) {
	const unsigned port = atomic_load(&published);
	if (port != 0) {
		(void)snprintf(url, capacity, "http://localhost:%u/", port);
	}
}

static void end_process(void* context) {
	(void)context;
	exit(0);
}

static int ending[2] = {-1, -1};

static void end_requested(int number) {
	(void)number;
	const char byte = 0;
	(void)!write(ending[1], &byte, 1);
}

static void* end_when_requested(void* unused) {
	(void)unused;
	char byte;
	while (read(ending[0], &byte, 1) < 0 && errno == EINTR) {
	}
	printf("Mac process ends on request.\n");
	exit(0);
}

static void end_on_signals(void) {
	pthread_t watcher;
	sigset_t only_ending;
	sigset_t kept;
	sigfillset(&only_ending);
	sigdelset(&only_ending, SIGTERM);
	sigdelset(&only_ending, SIGHUP);
	pthread_sigmask(SIG_SETMASK, &only_ending, &kept);
	const bool started =
		pipe(ending) == 0 &&
		pthread_create(&watcher, NULL, end_when_requested, NULL) == 0;
	pthread_sigmask(SIG_SETMASK, &kept, NULL);
	if (!started) {
		printf("The Mac process cannot end cleanly on TERM: %s.\n",
			   strerror(errno));
		return;
	}
	struct sigaction ending_action = {.sa_handler = end_requested,
									  .sa_flags = SA_RESTART};
	sigemptyset(&ending_action.sa_mask);
	sigaction(SIGTERM, &ending_action, NULL);
	sigaction(SIGHUP, &ending_action, NULL);
}

static uint16_t control_port(void) {
	struct sockaddr_in address = {.sin_family = AF_INET,
								  .sin_addr.s_addr = htonl(INADDR_LOOPBACK)};
	socklen_t length = sizeof(address);
	const int probe = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	const bool bound =
		probe >= 0 &&
		bind(probe, (struct sockaddr*)&address, sizeof(address)) == 0 &&
		getsockname(probe, (struct sockaddr*)&address, &length) == 0;
	if (probe >= 0) {
		close(probe);
	}
	return bound ? ntohs(address.sin_port) : 0;
}

static uint16_t listening_port(void) {
	for (int fd = 0; fd < getdtablesize(); fd++) {
		int type = 0;
		socklen_t size = sizeof(type);
		struct sockaddr_storage address;
		socklen_t length = sizeof(address);
		struct sockaddr_storage peer;
		socklen_t peer_length = sizeof(peer);
		if (getsockopt(fd, SOL_SOCKET, SO_TYPE, &type, &size) != 0 ||
			type != SOCK_STREAM ||
			getsockname(fd, (struct sockaddr*)&address, &length) != 0 ||
			getpeername(fd, (struct sockaddr*)&peer, &peer_length) == 0) {
			continue;
		}
		if (address.ss_family == AF_INET6) {
			return ntohs(((struct sockaddr_in6*)&address)->sin6_port);
		}
		if (address.ss_family == AF_INET) {
			return ntohs(((struct sockaddr_in*)&address)->sin_port);
		}
	}
	return 0;
}

static const ServiceSystem* served;

static void service_key(void* context, int code, bool down) {
	input_held_key(INPUT_SOURCE_SERVICE, served->key, context, code, down);
}

void app_main(void) {
	if (getenv("ESP386_STARVE") != NULL) {
		mac_starve_run();
	}
	budget_apply();
	const char* port = getenv("ESP386_PORT");
	if (port != NULL) {
		config.port = (uint16_t)strtoul(port, NULL, 10);
	}
	const char* storage = getenv("ESP386_STORAGE");
	config.storage_root = storage != NULL ? storage : "storage";
	mkdir(config.storage_root, 0775);
	(void)storage_init(config.storage_root);
	static char settings_path[512];
	const char* record = getenv("ESP386_SETTINGS");
	(void)snprintf(settings_path, sizeof(settings_path), "%s/.settings",
				   config.storage_root);
	const ConsoleConfig console = {
		.settings_path = record != NULL ? record : settings_path,
		.storage_root = config.storage_root,
		.version = "Mac",
		.status = status,
		.reboot = end_process};
	(void)console_init(&console);
	signal(SIGPIPE, SIG_IGN);
	end_on_signals();
	static const uint8_t base_mac[6] = {0x24, 0x6F, 0x28, 0x00, 0x00, 0x00};
	machine_roms(_binary_bios_bin_start,
				 (size_t)((uintptr_t)_binary_bios_bin_end -
						  (uintptr_t)_binary_bios_bin_start),
				 _binary_vgabios_bin_start,
				 (size_t)((uintptr_t)_binary_vgabios_bin_end -
						  (uintptr_t)_binary_vgabios_bin_start));
	const bool embedded = getenv("ESP386_EMBEDDED_BIOS") != NULL;
	const ConsoleSettings settings = console_settings();
	network_start(base_mac);
	const GuestConfig guest = {
		.ethernet = &ethernet,
		.storage_root = config.storage_root,
		.base_mac = base_mac,
		.bios = embedded ? ":bios" : getenv("ESP386_BIOS"),
		.vga_bios = embedded ? ":vgabios" : getenv("ESP386_VGA_BIOS"),
		.disk = getenv("ESP386_DISK"),
		.floppy = getenv("ESP386_FLOPPY"),
		.cdrom = getenv("ESP386_CDROM"),
		.version = "Mac",
		.address = address,
		.leds = radio_bluetooth_leds};
	const ServiceSystem* system =
		guest.bios != NULL && !settings.safe ? guest_start(&guest) : NULL;
	if (system == NULL) {
		system = dummy_system(settings.safe ? SAFE_NOTICE : NULL);
	}
	system = console_bind(system);
	input_held_start();
	(void)radio_bluetooth_start(system->key, system->mouse, system->context);
	served = system;
	static ServiceSystem held;
	held = *system;
	held.key = service_key;
	if (config.port == 0) {
		config.control_port = control_port();
	}
	if (service_start(&config, &held) != ESP_OK) {
		return;
	}
	if (config.port == 0) {
		config.port = listening_port();
	}
	atomic_store(&published, config.port);
	printf("Virtual console: http://localhost:%u/\n", (unsigned)config.port);
	fflush(stdout);
	for (;;) {
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}
