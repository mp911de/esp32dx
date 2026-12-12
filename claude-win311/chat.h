#ifndef CLAUDE_CHAT_H
#define CLAUDE_CHAT_H

enum {
	CHAT_JSON_MAX = 48000,
	CHAT_MESSAGES_MAX = 200,
	MESSAGE_MAX = 4000,
	RESPONSE_MAX = 16000,
	MODEL_MAX = 64,
	ERROR_MAX = 160
};

typedef enum { ROLE_USER, ROLE_ASSISTANT } Role;

typedef struct {
	Role role;
	unsigned offset;
	unsigned length;
} Message;

typedef struct {
	unsigned count;
	unsigned used;
	unsigned encoded;
	Message message[CHAT_MESSAGES_MAX];
	char text[CHAT_JSON_MAX];
} Chat;

typedef enum {
	REPLY_OK,
	REPLY_ERROR,
	REPLY_GARBLED,
	REPLY_INCOMPLETE
} ReplyKind;

typedef struct {
	ReplyKind kind;
	unsigned status;
	unsigned length;
	char content[RESPONSE_MAX];
	char model[MODEL_MAX];
	char error[ERROR_MAX];
} Reply;

void chat_clear(Chat* chat);
int chat_room(const Chat* chat, const char* text, unsigned length);
int chat_add(Chat* chat, Role role, const char* text, unsigned length);
void chat_undo(Chat* chat);
const char* chat_text(const Chat* chat, unsigned index);
unsigned chat_write(const Chat* chat, char* out);
int chat_read(Chat* chat, const char* json, unsigned length);
void chat_decode(Reply* reply, const char* body, unsigned length);

#endif
