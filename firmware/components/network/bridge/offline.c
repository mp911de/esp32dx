#include "offline.h"

#include <string.h>

enum {
	ETHERNET_HEADER = 14,
	ARP_FRAME = 42,
	IP = ETHERNET_HEADER,
	IP_HEADER = 20,
	UDP_HEADER = 8,
	DHCP_OPTIONS = 240,
	DHCP_SIZE = 300,
	REPLY = IP + IP_HEADER + UDP_HEADER,
	SERVER_PORT = 67,
	CLIENT_PORT = 68,
	OPTION_ADDRESS = 50,
	OPTION_KIND = 53,
	DISCOVER = 1,
	OFFER = 2,
	REQUEST = 3,
	ACK = 5,
	NAK = 6
};

_Static_assert(BRIDGE_ANSWER_MAX == REPLY + DHCP_SIZE,
			   "The answer holds one DHCP frame");

static const uint8_t SERVER_MAC[6] = {0x02, 0x00, 0x5e, 0x00, 0x02, 0x01};
static const uint8_t SERVER[4] = {192, 0, 2, 1};
static const uint8_t ADDRESS[4] = {192, 0, 2, 15};
static const uint8_t COOKIE[4] = {0x63, 0x82, 0x53, 0x63};
static const uint8_t LEASE[] = {51, 4, 0, 0, 2, 88, 1, 4, 255, 255, 255, 0};

static unsigned read16(const uint8_t* bytes) {
	return (unsigned)bytes[0] << 8 | bytes[1];
}

static void write16(uint8_t* bytes, unsigned value) {
	bytes[0] = (uint8_t)(value >> 8);
	bytes[1] = (uint8_t)value;
}

static bool answer_arp(Bridge* bridge, const uint8_t* frame, size_t size) {
	static const uint8_t request[8] = {0, 1, 8, 0, 6, 4, 0, 1};
	if (size < ARP_FRAME || memcmp(frame + 14, request, 8) != 0 ||
		memcmp(frame + 38, SERVER, 4) != 0) {
		return false;
	}
	uint8_t* reply = bridge->answer.bytes;
	memcpy(reply, frame + 6, 6);
	memcpy(reply + 6, SERVER_MAC, 6);
	memcpy(reply + 12, frame + 12, 9);
	reply[21] = 2;
	memcpy(reply + 22, SERVER_MAC, 6);
	memcpy(reply + 28, SERVER, 4);
	memcpy(reply + 32, frame + 22, 10);
	memset(reply + ARP_FRAME, 0, 60 - ARP_FRAME);
	bridge->answer.size = 60;
	return true;
}

static const uint8_t* find_option(const uint8_t* options, size_t size,
								  uint8_t wanted, uint8_t length) {
	size_t i = 0;
	while (i < size && options[i] != 255) {
		if (options[i] == 0) {
			i++;
			continue;
		}
		if (i + 2 > size || i + 2 + options[i + 1] > size) {
			return NULL;
		}
		if (options[i] == wanted && options[i + 1] == length) {
			return options + i + 2;
		}
		i += 2U + options[i + 1];
	}
	return NULL;
}

static void send_reply(Bridge* bridge, const uint8_t* request, uint8_t kind) {
	uint8_t* frame = bridge->answer.bytes;
	memset(frame, 0, sizeof(bridge->answer.bytes));
	memset(frame, 0xff, 6);
	memcpy(frame + 6, SERVER_MAC, 6);
	frame[12] = 8;

	uint8_t* ip = frame + IP;
	ip[0] = 0x45;
	write16(ip + 2, IP_HEADER + UDP_HEADER + DHCP_SIZE);
	ip[8] = 64;
	ip[9] = 17;
	memcpy(ip + 12, SERVER, 4);
	memset(ip + 16, 0xff, 4);
	write16(ip + 10, guest_port_checksum_finish(
						 guest_port_checksum_add(0, ip, IP_HEADER)));

	uint8_t* udp = ip + IP_HEADER;
	write16(udp, SERVER_PORT);
	write16(udp + 2, CLIENT_PORT);
	write16(udp + 4, UDP_HEADER + DHCP_SIZE);

	uint8_t* dhcp = udp + UDP_HEADER;
	dhcp[0] = 2;
	dhcp[1] = 1;
	dhcp[2] = 6;
	memcpy(dhcp + 4, request + 4, 4);
	memcpy(dhcp + 10, request + 10, 2);
	memcpy(dhcp + 28, request + 28, 16);
	memcpy(dhcp + 236, COOKIE, 4);
	uint8_t* option = dhcp + DHCP_OPTIONS;
	*option++ = OPTION_KIND;
	*option++ = 1;
	*option++ = kind;
	*option++ = 54;
	*option++ = 4;
	memcpy(option, SERVER, 4);
	option += 4;
	if (kind != NAK) {
		memcpy(dhcp + 16, ADDRESS, 4);
		memcpy(option, LEASE, sizeof(LEASE));
		option += sizeof(LEASE);
	}
	*option = 255;

	const uint32_t pseudo =
		guest_port_checksum_add(17 + UDP_HEADER + DHCP_SIZE, ip + 12, 8);
	const uint16_t sum = guest_port_checksum_finish(
		guest_port_checksum_add(pseudo, udp, UDP_HEADER + DHCP_SIZE));
	write16(udp + 6, sum != 0 ? sum : 0xffff);
	bridge->answer.size = sizeof(bridge->answer.bytes);
}

static bool answer_dhcp(Bridge* bridge, const uint8_t* frame, size_t size) {
	if (size < IP + IP_HEADER) {
		return false;
	}
	const uint8_t* ip = frame + IP;
	const size_t header = (ip[0] & 15U) * 4U;
	const size_t start = IP + header + UDP_HEADER;
	if (ip[0] >> 4 != 4 || header < IP_HEADER || ip[9] != 17 ||
		(read16(ip + 6) & 0x3fffU) != 0 || size < start + DHCP_OPTIONS ||
		read16(ip + header + 2) != SERVER_PORT) {
		return false;
	}
	const uint8_t* dhcp = frame + start;
	if (dhcp[0] != 1 || dhcp[1] != 1 || dhcp[2] != 6 ||
		memcmp(dhcp + 236, COOKIE, 4) != 0) {
		return false;
	}
	const uint8_t* options = dhcp + DHCP_OPTIONS;
	const size_t length = size - start - DHCP_OPTIONS;
	const uint8_t* kind = find_option(options, length, OPTION_KIND, 1);
	if (kind == NULL) {
		return false;
	}
	const bool link = atomic_load(&bridge->link);
	if (*kind == DISCOVER && !link) {
		send_reply(bridge, dhcp, OFFER);
		return true;
	}
	const uint8_t* wanted = find_option(options, length, OPTION_ADDRESS, 4);
	const bool remembered = *kind == REQUEST && wanted != NULL &&
							read16(dhcp + 12) == 0 && read16(dhcp + 14) == 0 &&
							find_option(options, length, 54, 4) == NULL;
	if (!link && remembered && memcmp(wanted, ADDRESS, 4) != 0) {
		send_reply(bridge, dhcp, NAK);
		return true;
	}
	if (*kind != REQUEST ||
		memcmp(wanted != NULL ? wanted : dhcp + 12, ADDRESS, 4) != 0) {
		return false;
	}
	send_reply(bridge, dhcp, link ? NAK : ACK);
	return true;
}

bool offline_answer(Bridge* bridge, const uint8_t* frame, size_t size) {
	switch (read16(frame + 12)) {
		case 0x0806:
			return answer_arp(bridge, frame, size);
		case 0x0800:
			return answer_dhcp(bridge, frame, size);
		default:
			return false;
	}
}
