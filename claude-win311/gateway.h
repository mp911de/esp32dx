#ifndef CLAUDE_GATEWAY_H
#define CLAUDE_GATEWAY_H

#include <windows.h>

#include "chat.h"

enum { WM_SOCKET = WM_USER + 1, TIMER_NET = 1 };

typedef enum { GATEWAY_PROGRESS, GATEWAY_FAILURE, GATEWAY_REPLY } GatewayEvent;

void gateway_start(HWND window, const Chat* chat,
				   void (*notify)(GatewayEvent, const char*, const Reply*));
void gateway_event(WPARAM socket, LPARAM event);
void gateway_tick(void);
void gateway_close(void);

#endif
