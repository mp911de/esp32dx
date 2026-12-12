#include "chat.h"

#include <string.h>

enum { JSON_DEPTH_MAX = 16 };

typedef struct {
	const char* p;
	const char* end;
	unsigned depth;
} Cursor;

static const char user_open[] = "{\"role\":\"user\",\"content\":\"";
static const char assistant_open[] = "{\"role\":\"assistant\",\"content\":\"";
static const char message_close[] = "\"}";

static unsigned escaped_size(unsigned char byte) {
	if (byte == '"' || byte == '\\' || byte == '\n' || byte == '\r' ||
		byte == '\t') {
		return 2;
	}
	return byte < 0x20 ? 6 : 1;
}

static unsigned message_size(Role role, const char* text, unsigned length) {
	unsigned size = (unsigned)(role == ROLE_USER ? sizeof user_open
												 : sizeof assistant_open) -
					1 + (unsigned)sizeof message_close - 1;
	unsigned i;
	for (i = 0; i < length; i++) {
		size += escaped_size((unsigned char)text[i]);
	}
	return size;
}

void chat_clear(Chat* chat) {
	chat->count = 0;
	chat->used = 0;
	chat->encoded = (unsigned)strlen("{\"messages\":[]}");
}

static long grown_size(const Chat* chat, Role role, const char* text,
					   unsigned length) {
	return (long)chat->encoded + (chat->count ? 1 : 0) +
		   (long)message_size(role, text, length);
}

int chat_room(const Chat* chat, const char* text, unsigned length) {
	return length <= MESSAGE_MAX && chat->count + 2 <= CHAT_MESSAGES_MAX &&
		   grown_size(chat, ROLE_USER, text, length) + 1 + RESPONSE_MAX <=
			   CHAT_JSON_MAX;
}

static int append(Chat* chat, Role role, unsigned length) {
	const char* text = chat->text + chat->used;
	long size = grown_size(chat, role, text, length);
	if (chat->count == CHAT_MESSAGES_MAX || size > CHAT_JSON_MAX ||
		role != (chat->count & 1 ? ROLE_ASSISTANT : ROLE_USER)) {
		return -1;
	}
	chat->message[chat->count].role = role;
	chat->message[chat->count].offset = chat->used;
	chat->message[chat->count].length = length;
	chat->count++;
	chat->used += length + 1;
	chat->text[chat->used - 1] = '\0';
	chat->encoded = (unsigned)size;
	return 0;
}

int chat_add(Chat* chat, Role role, const char* text, unsigned length) {
	if ((long)chat->used + length + 1 > CHAT_JSON_MAX) {
		return -1;
	}
	memmove(chat->text + chat->used, text, length);
	return append(chat, role, length);
}

void chat_undo(Chat* chat) {
	const Message* last;
	if (chat->count == 0) {
		return;
	}
	last = &chat->message[--chat->count];
	chat->encoded -= message_size(last->role, chat->text + last->offset,
								  last->length) +
					 (chat->count ? 1 : 0);
	chat->used = last->offset;
}

const char* chat_text(const Chat* chat, unsigned index) {
	return chat->text + chat->message[index].offset;
}

static char* put(char* out, const char* text) {
	unsigned length = (unsigned)strlen(text);
	memcpy(out, text, length);
	return out + length;
}

static char* escape(char* out, const char* text, unsigned length) {
	static const char hex[] = "0123456789abcdef";
	unsigned i;
	for (i = 0; i < length; i++) {
		unsigned char byte = (unsigned char)text[i];
		if (byte == '"' || byte == '\\') {
			*out++ = '\\';
			*out++ = (char)byte;
		} else if (byte == '\n') {
			out = put(out, "\\n");
		} else if (byte == '\r') {
			out = put(out, "\\r");
		} else if (byte == '\t') {
			out = put(out, "\\t");
		} else if (byte < 0x20) {
			out = put(out, "\\u00");
			*out++ = hex[byte >> 4];
			*out++ = hex[byte & 15];
		} else {
			*out++ = (char)byte;
		}
	}
	return out;
}

unsigned chat_write(const Chat* chat, char* out) {
	char* start = out;
	unsigned i;
	out = put(out, "{\"messages\":[");
	for (i = 0; i < chat->count; i++) {
		const Message* message = &chat->message[i];
		if (i) {
			*out++ = ',';
		}
		out = put(out, message->role == ROLE_USER ? user_open : assistant_open);
		out = escape(out, chat->text + message->offset, message->length);
		out = put(out, message_close);
	}
	out = put(out, "]}");
	return (unsigned)(out - start);
}

static void space(Cursor* c) {
	while (c->p < c->end &&
		   (*c->p == ' ' || *c->p == '\t' || *c->p == '\r' || *c->p == '\n')) {
		c->p++;
	}
}

static int take(Cursor* c, char expected) {
	space(c);
	if (c->p < c->end && *c->p == expected) {
		c->p++;
		return 1;
	}
	return 0;
}

static int hex_digit(char digit) {
	if (digit >= '0' && digit <= '9') {
		return digit - '0';
	}
	if (digit >= 'a' && digit <= 'f') {
		return digit - 'a' + 10;
	}
	if (digit >= 'A' && digit <= 'F') {
		return digit - 'A' + 10;
	}
	return -1;
}

static int string(Cursor* c, char* out, unsigned capacity, unsigned* length) {
	unsigned size = 0;
	if (!take(c, '"')) {
		return -1;
	}
	for (;;) {
		char byte;
		if (c->p == c->end) {
			return -1;
		}
		byte = *c->p++;
		if (byte == '"') {
			break;
		}
		if ((unsigned char)byte < 0x20) {
			return -1;
		}
		if (byte == '\\') {
			if (c->p == c->end) {
				return -1;
			}
			byte = *c->p++;
			switch (byte) {
				case '"':
				case '\\':
				case '/':
					break;
				case 'b':
					byte = '\b';
					break;
				case 'f':
					byte = '\f';
					break;
				case 'n':
					byte = '\n';
					break;
				case 'r':
					byte = '\r';
					break;
				case 't':
					byte = '\t';
					break;
				case 'u': {
					unsigned value = 0;
					int i;
					if (c->end - c->p < 4) {
						return -1;
					}
					for (i = 0; i < 4; i++) {
						int digit = hex_digit(*c->p++);
						if (digit < 0) {
							return -1;
						}
						value = value << 4 | (unsigned)digit;
					}
					byte = value == 0 || value > 0xff ? '?' : (char)value;
					break;
				}
				default:
					return -1;
			}
		}
		if (out) {
			if (size + 1 >= capacity) {
				return -2;
			}
			out[size] = byte;
		}
		size++;
	}
	if (out) {
		out[size] = '\0';
	}
	if (length) {
		*length = size;
	}
	return 0;
}

static int skip(Cursor* c);

static int skip_items(Cursor* c, char close, int keyed) {
	if (++c->depth > JSON_DEPTH_MAX) {
		return -1;
	}
	if (!take(c, close)) {
		do {
			if ((keyed && (string(c, NULL, 0, NULL) || !take(c, ':'))) ||
				skip(c)) {
				return -1;
			}
		} while (take(c, ','));
		if (!take(c, close)) {
			return -1;
		}
	}
	c->depth--;
	return 0;
}

static int skip(Cursor* c) {
	space(c);
	if (c->p == c->end) {
		return -1;
	}
	if (*c->p == '"') {
		return string(c, NULL, 0, NULL);
	}
	if (take(c, '{')) {
		return skip_items(c, '}', 1);
	}
	if (take(c, '[')) {
		return skip_items(c, ']', 0);
	}
	if (!strchr("-0123456789tfn", *c->p)) {
		return -1;
	}
	while (c->p < c->end && strchr("+-.0123456789eEtruefalsn", *c->p)) {
		c->p++;
	}
	return 0;
}

typedef int (*Member)(Cursor* c, const char* key, void* context);

static int object(Cursor* c, Member member, void* context) {
	char key[16];
	if (!take(c, '{') || ++c->depth > JSON_DEPTH_MAX) {
		return -1;
	}
	if (!take(c, '}')) {
		do {
			int result = string(c, key, sizeof key, NULL);
			if (result == -2) {
				key[0] = '\0';
				result = 0;
			}
			if (result || !take(c, ':') || member(c, key, context)) {
				return -1;
			}
		} while (take(c, ','));
		if (!take(c, '}')) {
			return -1;
		}
	}
	c->depth--;
	return 0;
}

typedef struct {
	Chat* chat;
	int role;
	int content;
	unsigned length;
} MessageRead;

static int message_member(Cursor* c, const char* key, void* context) {
	MessageRead* read = context;
	Chat* chat = read->chat;
	if (strcmp(key, "role") == 0) {
		char role[16];
		if (string(c, role, sizeof role, NULL)) {
			return -1;
		}
		read->role = strcmp(role, "user") == 0		  ? ROLE_USER
					 : strcmp(role, "assistant") == 0 ? ROLE_ASSISTANT
													  : -1;
		return read->role < 0 ? -1 : 0;
	}
	if (strcmp(key, "content") == 0) {
		read->content = 1;
		return string(c, chat->text + chat->used, CHAT_JSON_MAX - chat->used,
					  &read->length)
				   ? -1
				   : 0;
	}
	return skip(c);
}

static int messages_member(Cursor* c, const char* key, void* context) {
	Chat* chat = context;
	if (strcmp(key, "messages") != 0) {
		return skip(c);
	}
	if (!take(c, '[')) {
		return -1;
	}
	if (take(c, ']')) {
		return 0;
	}
	do {
		MessageRead read = {0, -1, 0, 0};
		read.chat = chat;
		if (object(c, message_member, &read) || read.role < 0 || !read.content ||
			append(chat, (Role)read.role, read.length)) {
			return -1;
		}
	} while (take(c, ','));
	return take(c, ']') ? 0 : -1;
}

int chat_read(Chat* chat, const char* json, unsigned length) {
	Cursor c;
	c.p = json;
	c.end = json + length;
	c.depth = 0;
	chat_clear(chat);
	if (object(&c, messages_member, chat)) {
		chat_clear(chat);
		return -1;
	}
	space(&c);
	if (c.p != c.end) {
		chat_clear(chat);
		return -1;
	}
	return 0;
}

static int content_member(Cursor* c, const char* key, void* context) {
	Reply* reply = context;
	if (strcmp(key, "content") == 0) {
		if (string(c, reply->content, sizeof reply->content, &reply->length)) {
			return -1;
		}
		reply->kind = REPLY_OK;
		return 0;
	}
	return skip(c);
}

static int choice_member(Cursor* c, const char* key, void* context) {
	return strcmp(key, "message") == 0 ? object(c, content_member, context)
									   : skip(c);
}

static int error_member(Cursor* c, const char* key, void* context) {
	Reply* reply = context;
	if (strcmp(key, "message") == 0) {
		int result = string(c, reply->error, sizeof reply->error, NULL);
		if (result == -2) {
			strcpy(reply->error + sizeof reply->error - 4, "...");
			result = 0;
		}
		return result;
	}
	return skip(c);
}

static int reply_member(Cursor* c, const char* key, void* context) {
	Reply* reply = context;
	if (strcmp(key, "model") == 0) {
		int result = string(c, reply->model, sizeof reply->model, NULL);
		return result == -2 ? 0 : result;
	}
	if (strcmp(key, "choices") == 0) {
		if (!take(c, '[') || object(c, choice_member, reply)) {
			return -1;
		}
		while (take(c, ',')) {
			if (skip(c)) {
				return -1;
			}
		}
		return take(c, ']') ? 0 : -1;
	}
	if (strcmp(key, "error") == 0) {
		return object(c, error_member, reply);
	}
	return skip(c);
}

void chat_decode(Reply* reply, const char* body, unsigned length) {
	Cursor c;
	c.p = body;
	c.end = body + length;
	c.depth = 0;
	if (object(&c, reply_member, reply)) {
		reply->kind = REPLY_GARBLED;
		reply->length = 0;
		reply->content[0] = '\0';
	}
	if (reply->status != 200) {
		reply->kind = REPLY_ERROR;
	} else if (reply->kind == REPLY_OK) {
		space(&c);
		if (c.p != c.end) {
			reply->kind = REPLY_GARBLED;
		}
	}
	return;
}
