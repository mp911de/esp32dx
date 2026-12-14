#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct {
	const char* state;
	bool led;
	unsigned accesses;
	uint64_t clock;
	const char* speed;
	bool fpu;
	bool preboot;
	unsigned countdown;
	bool counting;
	unsigned screen_keys;
	const char* attached;
	const char* cdrom;
	const char* revision;
	bool pending;
	bool read_write;
	bool fork;
	const char* source;
	const char* backing;
	const char* error;
} ServiceGuestStatus;

size_t service_guest_status(const ServiceGuestStatus* status, char* json,
							size_t capacity);
