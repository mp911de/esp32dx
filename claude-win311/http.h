#ifndef CLAUDE_HTTP_H
#define CLAUDE_HTTP_H

#include "chat.h"

enum { REQUEST_HEAD_MAX = 200 };

unsigned chat_request(char* out, const char* host, unsigned port,
					  const Chat* chat);
void chat_reply(Reply* reply, const char* response, unsigned length);
int chat_address(const char* text, unsigned char address[4]);

#endif
