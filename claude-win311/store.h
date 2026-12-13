#ifndef CLAUDE_STORE_H
#define CLAUDE_STORE_H

#include "chat.h"

enum { STORE_NO_ID = 0 };

int store_init(unsigned instance, char* model);
void store_model(const char* model);
unsigned store_gateway(char* host, unsigned capacity);
void store_list(void (*visit)(unsigned, const Chat*), Chat* scratch);
int store_load(unsigned number, Chat* target);
int store_save(unsigned number, const Chat* source, int created);
unsigned store_next(void);

#endif
