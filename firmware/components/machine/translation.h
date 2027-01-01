#pragma once

#include <stdbool.h>
#include <stddef.h>

enum { BART_ARENA_BYTES = 0x200000 };

void translation_start(void);
bool translation_pull(void);
const char* translation_json(void);
size_t translation_panel(char* json, size_t capacity);
bool translation_clear(void);
