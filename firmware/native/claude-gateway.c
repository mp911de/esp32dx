#include "claude-gateway.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
	const char* request;
	const char* status;
	const char* body;
	size_t cut;
	int last;
} Exchange;

#define REPLY(content)                                                      \
	"{\"id\":\"canned\",\"object\":\"chat.completion\",\"model\":\"claude-" \
	"fable-5-2\",\"choices\":[{\"index\":0,\"message\":{\"role\":"          \
	"\"assistant\",\"content\":\"" content "\"},\"finish_reason\":\"stop\"}]}"

#define HELLO "Hallo! Womit kann ich dir helfen?"

static const Exchange exchanges[] = {
	{"{\"messages\":[{\"role\":\"user\",\"content\":\"hallo\"}]}", "200 OK",
	 REPLY(HELLO), 0, 0},
	{"{\"messages\":[{\"role\":\"user\",\"content\":\"hallo\"},{\"role\":"
	 "\"assistant\",\"content\":\"" HELLO "\"},{\"role\":\"user\",\"content\":"
	 "\"Was macht HIMEM.SYS?\"}]}",
	 "200 OK",
	 REPLY(
		 "HIMEM.SYS ist der XMS-Treiber von MS-DOS. Er verwaltet den "
		 "Speicher oberhalb von 1 MB und macht ihn Programmen zug\xe4nglich."
		 "\\n\\nDrei Dinge erledigt er:\\n\\n1. Er stellt den "
		 "Erweiterungsspeicher "
		 "(XMS) bereit, den Windows und viele Spiele brauchen.\\n\\n2. Er "
		 "verwaltet die High Memory Area, die ersten 64 KB oberhalb von 1 MB. "
		 "Mit DOS=HIGH l\xe4"
		 "dt DOS sich selbst dorthin und gibt "
		 "konventionellen Speicher frei.\\n\\n3. Er schaltet die A20-Leitung, "
		 "ohne die die HMA nicht erreichbar ist.\\n\\nIn der CONFIG.SYS steht "
		 "er als erste Zeile:\\n\\nDEVICE=C:\\\\DOS\\\\HIMEM.SYS\\n\\nDanach "
		 "folgen EMM386.EXE, falls ein Programm EMS braucht, und "
		 "DOS=HIGH,UMB.\\n\\nBeim Start pr\xfc"
		 "ft HIMEM den Speicher und "
		 "meldet \\\"HIMEM testet den erweiterten Speicher...beendet.\\\"\\n\\n"
		 "Ohne HIMEM.SYS startet Windows 3.11 im erweiterten Modus nicht."),
	 0, 0},
	{"{\"messages\":[{\"role\":\"user\",\"content\":\"Umlaute bitte\"}]}",
	 "200 OK",
	 REPLY("Gr\xfc\xdf"
		   "e aus K\xf6ln! \xc4pfel, \xd6l und \xdc"
		   "bermut kosten zusammen 5 \x80."),
	 0, 0},
	{"{\"role\":\"user\",\"content\":\"Fehler bitte\"}]}", "502 Bad Gateway",
	 "{\"error\":{\"message\":\"The AI provider refused the request.\","
	 "\"type\":\"provider\"}}",
	 0, 1},
	{"{\"role\":\"user\",\"content\":\"Abbruch bitte\"}]}", "200 OK",
	 REPLY("Diese Antwort bricht mitten im Satz ab und kommt nie an."), 60, 1},
};

static const char unreadable[] =
	"{\"error\":{\"message\":\"The gateway could not read the request.\","
	"\"type\":\"request\"}}";

static int open_slot(void* context, unsigned slot) {
	ClaudeGateway* gateway = context;
	ClaudeGatewaySlot* s = &gateway->slot[slot];
	s->size = 0;
	s->reply_size = 0;
	s->offset = 0;
	s->ready = 0;
	return 0;
}

static void answer(ClaudeGatewaySlot* s, const char* status, const char* body,
				   size_t cut) {
	size_t length = strlen(body);
	int head = snprintf(s->reply, sizeof(s->reply),
						"HTTP/1.1 %s\r\nContent-Type: "
						"application/json;charset=windows-1252\r\n"
						"Content-Length: %zu\r\n\r\n",
						status, length);
	size_t sent = cut ? cut : length;
	memcpy(s->reply + head, body, sent);
	s->reply_size = (size_t)head + sent;
	s->ready = 1;
}

static void complete(ClaudeGatewaySlot* s) {
	s->request[s->size] = '\0';
	char* body = strstr(s->request, "\r\n\r\n");
	if (body == NULL) {
		return;
	}
	*body = '\0';
	body += 4;
	const char* length = strstr(s->request, "\r\nContent-Length: ");
	size_t expected = length ? strtoul(length + 18, NULL, 10) : 0;
	size_t have = s->size - (size_t)(body - s->request);
	if (have < expected) {
		body[-4] = '\r';
		return;
	}
	if (strncmp(s->request, "POST /v1/chat/completions HTTP/1.0\r\n", 36) ==
			0 &&
		strstr(s->request,
			   "\r\nContent-Type: application/json; charset=windows-1252") &&
		strstr(s->request, "\r\nConnection: close") && have == expected) {
		for (size_t i = 0; i < sizeof(exchanges) / sizeof(exchanges[0]); i++) {
			const char* request = exchanges[i].request;
			size_t size = strlen(request);
			if (exchanges[i].last
					? have > size && body[0] == '{' &&
						  strcmp(body + have - size, request) == 0 &&
						  (body[have - size - 1] == ',' ||
						   body[have - size - 1] == '[')
					: strcmp(body, request) == 0) {
				answer(s, exchanges[i].status, exchanges[i].body,
					   exchanges[i].cut);
				return;
			}
		}
	}
	answer(s, "400 Bad Request", unreadable, 0);
}

static int write_slot(void* context, unsigned slot, const uint8_t* data,
					  size_t size) {
	ClaudeGateway* gateway = context;
	ClaudeGatewaySlot* s = &gateway->slot[slot];
	if (s->ready || size == 0) {
		return 0;
	}
	if (size >= sizeof(s->request) - s->size) {
		return -1;
	}
	memcpy(s->request + s->size, data, size);
	s->size += size;
	complete(s);
	return 0;
}

static long read_slot(void* context, unsigned slot, uint8_t* data, size_t size,
					  uint64_t time_us) {
	ClaudeGateway* gateway = context;
	ClaudeGatewaySlot* s = &gateway->slot[slot];
	(void)time_us;
	if (!s->ready) {
		return 0;
	}
	if (s->offset == s->reply_size) {
		return GUESTNET_STREAM_END;
	}
	size_t part = s->reply_size - s->offset;
	part = part > size ? size : part;
	memcpy(data, s->reply + s->offset, part);
	s->offset += part;
	return (long)part;
}

GuestNetStream claude_gateway_stream(ClaudeGateway* gateway) {
	return (GuestNetStream){.open = open_slot,
							.write = write_slot,
							.read = read_slot,
							.context = gateway};
}
