#include "http.h"

#include <stdio.h>
#include <string.h>

unsigned chat_request(char* out, const char* host, unsigned port,
					  const Chat* chat) {
	int head =
		snprintf(out, REQUEST_HEAD_MAX,
				 "POST /v1/chat/completions HTTP/1.0\r\n"
				 "Host: %.64s:%u\r\n"
				 "Content-Type: application/json; charset=windows-1252\r\n"
				 "Content-Length: %u\r\n"
				 "Connection: close\r\n\r\n",
				 host, port, chat->encoded);
	return (unsigned)head + chat_write(chat, out + head);
}

static int header_is(const char* line, const char* name) {
	unsigned i;
	for (i = 0; name[i]; i++) {
		char a = line[i];
		if (a >= 'A' && a <= 'Z') {
			a = (char)(a - 'A' + 'a');
		}
		if (a != name[i]) {
			return 0;
		}
	}
	return 1;
}

static long number(const char* p, const char* end) {
	long value = 0;
	while (p < end && *p == ' ') {
		p++;
	}
	if (p == end || *p < '0' || *p > '9') {
		return -1;
	}
	while (p < end && *p >= '0' && *p <= '9') {
		value = value * 10 + (*p++ - '0');
		if (value > 0xffffL) {
			return -1;
		}
	}
	while (p < end && (*p == ' ' || *p == '\t')) {
		p++;
	}
	return p == end ? value : -1;
}

void chat_reply(Reply* reply, const char* response, unsigned length) {
	const char* end = response + length;
	const char* line = response;
	long content_length = -1;
	long status;
	memset(reply, 0, sizeof *reply);
	reply->kind = REPLY_GARBLED;
	if (length < 12 || memcmp(response, "HTTP/1.", 7) != 0 ||
		response[8] != ' ') {
		return;
	}
	status = number(response + 9, response + 12);
	if (status < 100 ||
		(length > 12 && response[12] != ' ' && response[12] != '\r')) {
		return;
	}
	reply->status = (unsigned)status;
	for (;;) {
		const char* next = line;
		while (next + 1 < end && !(next[0] == '\r' && next[1] == '\n')) {
			next++;
		}
		if (next + 1 >= end) {
			reply->kind = REPLY_INCOMPLETE;
			return;
		}
		if (next == line) {
			line += 2;
			break;
		}
		if (next - line >= 15 && header_is(line, "content-length:")) {
			content_length = number(line + 15, next);
			if (content_length < 0) {
				return;
			}
		}
		line = next + 2;
	}
	if (content_length < 0) {
		return;
	}
	if (end - line < content_length) {
		reply->kind = REPLY_INCOMPLETE;
		return;
	}
	if (end - line == content_length) {
		chat_decode(reply, line, (unsigned)content_length);
	}
}

int chat_address(const char* text, unsigned char address[4]) {
	int part;
	for (part = 0; part < 4; part++) {
		unsigned value = 0;
		int digits = 0;
		while (*text >= '0' && *text <= '9' && digits < 3) {
			value = value * 10 + (unsigned)(*text++ - '0');
			digits++;
		}
		if (digits == 0 || value > 255 || (*text >= '0' && *text <= '9')) {
			return -1;
		}
		address[part] = (unsigned char)value;
		if (part < 3 && *text++ != '.') {
			return -1;
		}
	}
	return *text == '\0' ? 0 : -1;
}
