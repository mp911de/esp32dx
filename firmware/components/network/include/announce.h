#pragma once

#include <stddef.h>
#include <stdint.h>

typedef struct {
	const char* key;
	const char* value;
} AnnounceText;

void network_announce(const char* host, uint16_t port, const AnnounceText* text,
					  size_t count);
void network_announce_text(const char* key, const char* value);
