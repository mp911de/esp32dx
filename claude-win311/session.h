#ifndef CLAUDE_SESSION_H
#define CLAUDE_SESSION_H

#include "chat.h"

typedef struct {
	unsigned number;
	Chat chat;
} Conversation;

void session_init(void (*visit)(unsigned, const Chat*));
const Conversation* session_current(void);
int session_open(unsigned number);
int session_busy(void);
int session_begin(const char* text, unsigned length);
Conversation* session_complete(const char* text, unsigned length, int* created);
void session_unsaved(Conversation* done, int created);
int session_cancel(char* draft);

#endif
