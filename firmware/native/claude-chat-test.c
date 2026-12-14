#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"

static int failures;
static Chat chat;
static Chat again;
static Reply reply;
static char buffer[REQUEST_HEAD_MAX + CHAT_JSON_MAX];
static char response[RESPONSE_MAX + 64];

#define CHECK(condition)                                                       \
	do {                                                                       \
		if (!(condition)) {                                                    \
			printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #condition);         \
			failures++;                                                        \
		}                                                                      \
	} while (0)

static void add(Role role, const char* text) {
	CHECK(chat_add(&chat, role, text, (unsigned)strlen(text)) == 0);
}

static unsigned http(const char* status, const char* body) {
	return (unsigned)snprintf(response, sizeof response,
							 "HTTP/1.1 %s\r\nContent-Type: "
							 "application/json;charset=windows-1252\r\n"
							 "Content-Length: %u\r\n\r\n%s",
							 status, (unsigned)strlen(body), body);
}

static void writes_the_contract_request(void) {
	static const char body[] =
		"{\"messages\":[{\"role\":\"user\",\"content\":\"hallo\"},{\"role\":"
		"\"assistant\",\"content\":\"...\"},{\"role\":\"user\",\"content\":"
		"\"...\"}]}";
	char expected[512];
	unsigned length;
	chat_clear(&chat);
	CHECK(chat_write(&chat, buffer) == 15 && memcmp(buffer, "{\"messages\":[]}", 15) == 0);
	add(ROLE_USER, "hallo");
	add(ROLE_ASSISTANT, "...");
	add(ROLE_USER, "...");
	length = chat_write(&chat, buffer);
	CHECK(length == sizeof body - 1 && memcmp(buffer, body, length) == 0);
	CHECK(chat.encoded == length);
	add(ROLE_ASSISTANT, "\"undo\"");
	chat_undo(&chat);
	CHECK(chat.count == 3 && chat.encoded == length);
	CHECK(chat_write(&chat, buffer) == length && memcmp(buffer, body, length) == 0);
	chat_clear(&again);
	chat_undo(&again);
	CHECK(again.count == 0 && again.encoded == 15);
	length = chat_request(buffer, "10.0.2.2", 8080, &chat);
	snprintf(expected, sizeof expected,
			"POST /v1/chat/completions HTTP/1.0\r\nHost: 10.0.2.2:8080\r\n"
			"Content-Type: application/json; charset=windows-1252\r\n"
			"Content-Length: %u\r\nConnection: close\r\n\r\n%s",
			(unsigned)sizeof body - 1, body);
	CHECK(length == strlen(expected) && memcmp(buffer, expected, length) == 0);
}

static void escapes_windows_1252_text(void) {
	static const char text[] = "a\"b\\c\nd\te\x01\xe4\x80\xff/";
	static const char json[] =
		"{\"messages\":[{\"role\":\"user\",\"content\":"
		"\"a\\\"b\\\\c\\nd\\te\\u0001\xe4\x80\xff/\"}]}";
	unsigned length;
	chat_clear(&chat);
	add(ROLE_USER, text);
	length = chat_write(&chat, buffer);
	CHECK(length == sizeof json - 1 && memcmp(buffer, json, length) == 0);
	CHECK(chat.encoded == length);
	CHECK(chat_read(&again, buffer, length) == 0);
	CHECK(again.count == 1 && again.message[0].role == ROLE_USER);
	CHECK(again.message[0].length == sizeof text - 1 &&
		  memcmp(chat_text(&again, 0), text, sizeof text) == 0);
	CHECK(again.encoded == chat.encoded);
}

static void reads_the_contract_reply(void) {
	unsigned length = http(
		"200 OK",
		"{\"id\":\"x\",\"object\":\"chat.completion\",\"model\":\"claude-fable-5-2\","
		"\"choices\":[{\"index\":0,\"message\":{\"role\":\"assistant\",\"content\":"
		"\"Hallo! \\\"Gr\\u00fc\\u00DFe\\\" \\\\ \\/ \\n\\r\\t \\u20ac \\u0000 "
		"\\ud83d\\ude00 \xe4\x80\"},\"finish_reason\":\"stop\"}],"
		"\"usage\":{\"prompt_tokens\":1,\"x\":[true,false,null,-1.5e3]}}");
	static const char content[] =
		"Hallo! \"Gr\xfc\xdf" "e\" \\ / \n\r\t ? ? ?? \xe4\x80";
	chat_reply(&reply, response, length);
	CHECK(reply.kind == REPLY_OK && reply.status == 200);
	CHECK(strcmp(reply.model, "claude-fable-5-2") == 0);
	CHECK(reply.length == sizeof content - 1 &&
		  memcmp(reply.content, content, sizeof content) == 0);
}

static void reads_the_contract_error(void) {
	static const char long_message[] =
		"Ein sehr langer Satz, der viel zu lang ist fuer die Statuszeile, "
		"und noch laenger, und noch laenger, und noch laenger, und noch "
		"laenger, und noch laenger, und hier endet er.";
	char body[400];
	unsigned length = http("502 Bad Gateway",
						   "{\"error\":{\"message\":\"Der Anbieter ist nicht "
						   "erreichbar.\",\"type\":\"upstream\"}}");
	chat_reply(&reply, response, length);
	CHECK(reply.kind == REPLY_ERROR && reply.status == 502);
	CHECK(strcmp(reply.error, "Der Anbieter ist nicht erreichbar.") == 0);
	length = http("500 Internal Server Error", "<html>oops</html>");
	chat_reply(&reply, response, length);
	CHECK(reply.kind == REPLY_ERROR && reply.status == 500 && reply.error[0] == '\0');
	snprintf(body, sizeof body, "{\"error\":{\"type\":\"x\",\"message\":\"%s\"}}", long_message);
	length = http("400 Bad Request", body);
	chat_reply(&reply, response, length);
	CHECK(reply.kind == REPLY_ERROR && strlen(reply.error) == ERROR_MAX - 1);
	CHECK(memcmp(reply.error, long_message, ERROR_MAX - 4) == 0 &&
		  strcmp(reply.error + ERROR_MAX - 4, "...") == 0);
}

static void every_split_of_a_reply_is_incomplete(void) {
	unsigned full = http("200 OK",
						 "{\"model\":\"m\",\"choices\":[{\"message\":{\"content\":\"ok\"}}]}");
	unsigned cut;
	for (cut = 0; cut < full; cut++) {
		chat_reply(&reply, response, cut);
		CHECK(reply.kind == REPLY_INCOMPLETE || reply.kind == REPLY_GARBLED);
		if (cut > 40) {
			CHECK(reply.kind == REPLY_INCOMPLETE);
		}
	}
	chat_reply(&reply, response, full);
	CHECK(reply.kind == REPLY_OK && strcmp(reply.content, "ok") == 0);
}

static void rejects_malformed_replies(void) {
	static const char* const bodies[] = {
		"{\"choices\":[]}",
		"{\"choices\":[{\"message\":{\"content\":7}}]}",
		"{\"choices\":[{\"message\":{\"content\":\"a\\x\"}}]}",
		"{\"choices\":[{\"message\":{\"content\":\"a\\u12\"}}]}",
		"{\"choices\":[{\"message\":{\"content\":\"a\nb\"}}]}",
		"{\"choices\":[{\"message\":{\"content\":\"ok\"}}]} trailing",
		"{\"choices\":[{\"message\":{\"content\":\"ok\"}}],}",
		"[1,2]",
		"",
	};
	static const char* const heads[] = {
		"HTTP/1.0 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\n{}\r\n0\r\n\r\n",
		"HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\n{}extra",
		"HTTP/1.0 200 OK\r\nContent-Length: x\r\n\r\n{}",
		"HTTP/1.0 200 OK\r\nContent-Length: 99999\r\n\r\n{}",
		"HTTP/1.0 2000 OK\r\nContent-Length: 2\r\n\r\n{}",
		"SMTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\n{}",
		"HTTP/1.0 200 OK\nContent-Length: 2\n\n{}",
	};
	unsigned i;
	for (i = 0; i < sizeof bodies / sizeof bodies[0]; i++) {
		chat_reply(&reply, response, http("200 OK", bodies[i]));
		CHECK(reply.kind == REPLY_GARBLED);
	}
	for (i = 0; i < sizeof heads / sizeof heads[0]; i++) {
		chat_reply(&reply, heads[i], (unsigned)strlen(heads[i]));
		CHECK(reply.kind == REPLY_GARBLED || reply.kind == REPLY_INCOMPLETE);
	}
	strcpy(response, "HTTP/1.0 200 OK\r\ncontent-LENGTH:  2 \r\n\r\n{}");
	chat_reply(&reply, response, (unsigned)strlen(response));
	CHECK(reply.kind == REPLY_GARBLED && reply.status == 200);
}

static unsigned reply_header(unsigned size) {
	return (unsigned)snprintf(response, sizeof response,
							  "HTTP/1.0 200 OK\r\nContent-Length: %u\r\n\r\n",
							  size);
}

static void survives_deep_nesting_and_noise(void) {
	const unsigned size = 64;
	unsigned length, head;
	unsigned i;
	unsigned long seed = 386;
	length = (unsigned)snprintf(buffer, sizeof buffer, "{\"model\":");
	for (i = 0; i < 5000; i++) {
		buffer[length++] = '[';
	}
	head = reply_header(length);
	memcpy(response + head, buffer, length);
	chat_reply(&reply, response, head + length);
	CHECK(reply.kind == REPLY_GARBLED);
	CHECK(chat_read(&again, buffer, length) == -1 && again.count == 0);
	head = reply_header(size);
	for (i = 0; i < 20000; i++) {
		unsigned j;
		for (j = 0; j < size; j++) {
			seed = seed * 1103515245UL + 12345UL;
			response[head + j] = "{}[]\":,\\u0aZ \x80"[(seed >> 16) % 15];
		}
		chat_reply(&reply, response, head + size);
		CHECK(reply.kind != REPLY_OK || reply.length < RESPONSE_MAX);
		chat_read(&again, response + head, size);
	}
}

static void reads_chat_files_strictly(void) {
	static const char* const bad[] = {
		"{\"messages\":[{\"role\":\"system\",\"content\":\"x\"}]}",
		"{\"messages\":[{\"role\":\"user\"}]}",
		"{\"messages\":[{\"content\":\"x\"}]}",
		"{\"messages\":[{\"role\":\"user\",\"content\":\"x\"}]",
		"{\"messages\":{}}",
		"not json",
	};
	static const char good[] =
		" {\"model\":\"m\", \"messages\" : [ {\"content\":\"a\",\"role\":\"user\"} ,"
		"{\"role\":\"assistant\",\"extra\":{\"k\":[1]},\"content\":\"b\"}] } ";
	unsigned i;
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		CHECK(chat_read(&again, bad[i], (unsigned)strlen(bad[i])) == -1);
		CHECK(again.count == 0 && again.encoded == 15);
	}
	CHECK(chat_read(&again, good, sizeof good - 1) == 0);
	CHECK(again.count == 2 && strcmp(chat_text(&again, 1), "b") == 0);
	CHECK(again.message[1].role == ROLE_ASSISTANT);
	CHECK(again.encoded == chat_write(&again, buffer));
}

static void keeps_room_for_a_full_reply(void) {
	static char text[MESSAGE_MAX + 1];
	unsigned added = 0;
	memset(text, 'x', sizeof text);
	chat_clear(&chat);
	CHECK(!chat_room(&chat, text, MESSAGE_MAX + 1));
	CHECK(chat_room(&chat, text, MESSAGE_MAX));
	while (chat_room(&chat, text, MESSAGE_MAX)) {
		CHECK(chat_add(&chat, ROLE_USER, text, MESSAGE_MAX) == 0);
		CHECK(chat.encoded + 1 + RESPONSE_MAX <= CHAT_JSON_MAX);
		CHECK(chat_add(&chat, ROLE_ASSISTANT, "ok", 2) == 0);
		added++;
	}
	CHECK(added == 7);
	chat_undo(&chat);
	memset(response, '"', RESPONSE_MAX);
	CHECK(chat_add(&chat, ROLE_ASSISTANT, response, RESPONSE_MAX / 2 - 40) == 0);
	CHECK(chat.encoded == chat_write(&chat, buffer));
	CHECK(chat_read(&again, buffer, chat.encoded) == 0 && again.count == chat.count);
	chat_clear(&chat);
	for (added = 0; added < CHAT_MESSAGES_MAX; added++) {
		CHECK(chat_add(&chat, added & 1 ? ROLE_ASSISTANT : ROLE_USER, "x", 1) == 0);
	}
	CHECK(chat_add(&chat, ROLE_USER, "x", 1) == -1);
	CHECK(!chat_room(&chat, "x", 1));
}

static void keeps_roles_alternating(void) {
	static const char* const bad[] = {
		"{\"messages\":[{\"role\":\"assistant\",\"content\":\"a\"}]}",
		"{\"messages\":[{\"role\":\"user\",\"content\":\"a\"},"
		"{\"role\":\"user\",\"content\":\"b\"}]}",
		"{\"messages\":[{\"role\":\"user\",\"content\":\"a\"},{\"role\":"
		"\"assistant\",\"content\":\"b\"},{\"role\":\"assistant\",\"content\":\"c\"}]}",
	};
	unsigned i;
	chat_clear(&chat);
	CHECK(chat_add(&chat, ROLE_ASSISTANT, "a", 1) == -1 && chat.count == 0);
	CHECK(chat_add(&chat, ROLE_USER, "a", 1) == 0);
	CHECK(chat_add(&chat, ROLE_USER, "b", 1) == -1 && chat.count == 1);
	CHECK(chat_add(&chat, ROLE_ASSISTANT, "c", 1) == 0);
	CHECK(chat_add(&chat, ROLE_ASSISTANT, "d", 1) == -1 && chat.count == 2);
	CHECK(chat.encoded == chat_write(&chat, buffer));
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		CHECK(chat_read(&again, bad[i], (unsigned)strlen(bad[i])) == -1);
	}
}

static void parses_gateway_addresses(void) {
	static const char* const bad[] = {"", "1.2.3", "1.2.3.4.5", "256.1.1.1",
									  "1.2.3.4x", " 1.2.3.4", "1..3.4", "1234.1.1.1",
									  "gateway"};
	unsigned char address[4];
	unsigned i;
	CHECK(chat_address("10.0.2.2", address) == 0);
	CHECK(address[0] == 10 && address[1] == 0 && address[2] == 2 && address[3] == 2);
	CHECK(chat_address("192.168.178.255", address) == 0 && address[3] == 255);
	for (i = 0; i < sizeof bad / sizeof bad[0]; i++) {
		CHECK(chat_address(bad[i], address) == -1);
	}
}

int main(void) {
	writes_the_contract_request();
	escapes_windows_1252_text();
	reads_the_contract_reply();
	reads_the_contract_error();
	every_split_of_a_reply_is_incomplete();
	rejects_malformed_replies();
	survives_deep_nesting_and_noise();
	reads_chat_files_strictly();
	keeps_room_for_a_full_reply();
	keeps_roles_alternating();
	parses_gateway_addresses();
	if (failures) {
		printf("claude-chat-test: %d failures\n", failures);
		return EXIT_FAILURE;
	}
	printf("claude-chat-test passed\n");
	return EXIT_SUCCESS;
}
