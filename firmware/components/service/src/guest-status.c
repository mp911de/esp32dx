#include "guest-status.h"

#include <stdio.h>
#include <string.h>

static size_t quoted(char* json, size_t capacity, const char* text) {
	if (!text) {
		if (capacity < 5) {
			return 0;
		}
		memcpy(json, "null", strlen("null") + 1);
		return 4;
	}
	if (capacity < 3) {
		return 0;
	}
	size_t used = 0;
	json[used++] = '"';
	for (const char* p = text; *p != '\0'; p++) {
		const unsigned char c = (unsigned char)*p;
		if (used + 8 >= capacity) {
			return 0;
		}
		if (c < 0x20) {
			used += (size_t)snprintf(json + used, 7, "\\u%04x", c);
		} else {
			if (c == '"' || c == '\\') {
				json[used++] = '\\';
			}
			json[used++] = *p;
		}
	}
	json[used++] = '"';
	json[used] = 0;
	return used;
}

static size_t drive_status(const ServiceGuestStatus* status, char* json,
						   size_t capacity) {
	size_t used = quoted(json, capacity, status->cdrom);
	if (!used) {
		return 0;
	}
	int n = snprintf(
		json + used, capacity - used,
		",\"floppy\":{\"revision\":\"%s\",\"pending\":%s,\"outcome\":\"%s\","
		"\"read_write\":%s,\"fork\":%s",
		status->revision, status->pending ? "true" : "false",
		status->error[0] ? "failed" : "ok",
		status->read_write ? "true" : "false", status->fork ? "true" : "false");
	if (n < 0 || (size_t)n >= capacity - used) {
		return 0;
	}
	used += (size_t)n;
	const struct {
		const char* name;
		const char* value;
	} fields[] = {{"source", status->source},
				  {"backing", status->backing},
				  {"error", status->error}};
	for (size_t i = 0; i < sizeof(fields) / sizeof(fields[0]); i++) {
		n = snprintf(json + used, capacity - used, ",\"%s\":", fields[i].name);
		if (n < 0 || (size_t)n >= capacity - used) {
			return 0;
		}
		used += (size_t)n;
		size_t count = quoted(json + used, capacity - used, fields[i].value);
		if (!count) {
			return 0;
		}
		used += count;
	}
	if (capacity - used < 3) {
		return 0;
	}
	memcpy(json + used, "}}", strlen("}}") + 1);
	return used + 2;
}

size_t service_guest_status(const ServiceGuestStatus* status, char* json,
							size_t capacity) {
	const int length = snprintf(
		json, capacity,
		"{\"name\":\"guest\",\"state\":\"%s\",\"led\":%s,"
		"\"accesses\":%u,\"clock\":%llu,\"speed\":\"%s\",\"fpu\":%s,"
		"\"preboot\":%s,\"countdown\":%u,"
		"\"counting\":%s,\"screen_keys\":%u,%s%s%s\"cdrom\":",
		status->state, status->led ? "true" : "false", status->accesses,
		(unsigned long long)status->clock, status->speed,
		status->fpu ? "true" : "false", status->preboot ? "true" : "false",
		status->countdown, status->counting ? "true" : "false",
		status->screen_keys, status->attached ? "\"attached\":\"" : "",
		status->attached ? status->attached : "",
		status->attached ? "\"," : "");
	if (length < 0 || (size_t)length >= capacity) {
		return 0;
	}
	const size_t used = (size_t)length;
	const size_t drives = drive_status(status, json + used, capacity - used);
	return drives ? used + drives : 0;
}
