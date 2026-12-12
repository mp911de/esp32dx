#ifndef CLAUDE_TALK_H
#define CLAUDE_TALK_H

#include <windows.h>

#include "chat.h"

void talk_register(HINSTANCE instance);
void talk_show(const Chat* chat);

#endif
