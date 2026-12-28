#include "setup-dns.h"

#include <errno.h>
#include <stdbool.h>
#include <string.h>

#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "lwip/sockets.h"
#include "priority.h"

enum {
	DNS_PORT = 53,
	DNS_STACK = 3072,
	DNS_PACKET = 512,
	DNS_HEADER = 12,
	DNS_ANSWER = 16,
	DNS_TTL_S = 60,
	DNS_TYPE_A = 1,
};

static const char* const TAG = "setup dns";

static uint32_t own;
static uint32_t mask;

static size_t dns_question_end(const uint8_t* packet, int length) {
	if (length < DNS_HEADER || (packet[2] & 0xf8U) != 0 || packet[4] != 0 ||
		packet[5] != 1) {
		return 0;
	}
	size_t at = DNS_HEADER;
	while (at < (size_t)length && packet[at] != 0) {
		if ((packet[at] & 0xc0U) != 0) {
			return 0;
		}
		at += (size_t)packet[at] + 1U;
	}
	return at + 5U <= (size_t)length ? at + 5U : 0;
}

static size_t dns_answer(uint8_t* packet, size_t end, uint32_t target) {
	const bool asks_address =
		packet[end - 4U] == 0 && packet[end - 3U] == DNS_TYPE_A;
	packet[2] = (uint8_t)(0x84U | (packet[2] & 0x01U));
	packet[3] = 0x80;
	packet[6] = 0;
	packet[7] = asks_address ? 1 : 0;
	memset(&packet[8], 0, 4);
	if (!asks_address) {
		return end;
	}
	const uint8_t record[DNS_ANSWER - 4] = {
		0xc0, DNS_HEADER, 0, DNS_TYPE_A, 0, 1, 0, 0, 0, DNS_TTL_S, 0, 4};
	memcpy(&packet[end], record, sizeof(record));
	memcpy(&packet[end + sizeof(record)], &target, sizeof(target));
	return end + DNS_ANSWER;
}

static void answer_dns(void* unused) {
	(void)unused;
	struct sockaddr_in bound = {.sin_family = AF_INET,
								.sin_port = htons(DNS_PORT),
								.sin_addr.s_addr = htonl(INADDR_ANY)};
	const int dns = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
	if (dns < 0 || bind(dns, (struct sockaddr*)&bound, sizeof(bound)) != 0) {
		ESP_LOGW(TAG, "The setup network answers no DNS: %d", errno);
		if (dns >= 0) {
			(void)close(dns);
		}
		vTaskDelete(NULL);
		return;
	}
	static uint8_t packet[DNS_PACKET];
	for (;;) {
		struct sockaddr_in from = {0};
		socklen_t from_length = sizeof(from);
		const int length = recvfrom(dns, packet, sizeof(packet) - DNS_ANSWER, 0,
									(struct sockaddr*)&from, &from_length);
		const bool setup_client = (from.sin_addr.s_addr & mask) == (own & mask);
		const size_t end = setup_client ? dns_question_end(packet, length) : 0;
		if (end != 0) {
			(void)sendto(dns, packet, dns_answer(packet, end, own), 0,
						 (struct sockaddr*)&from, from_length);
		}
	}
}

void setup_dns_start(uint32_t address, uint32_t netmask) {
	own = address;
	mask = netmask;
	if (xTaskCreatePinnedToCore(answer_dns, "setup dns", DNS_STACK, NULL,
								PRIORITY_WIFI, NULL, CORE_DEVICES) != pdPASS) {
		ESP_LOGW(TAG, "The setup network answers no DNS: no task");
	}
}
