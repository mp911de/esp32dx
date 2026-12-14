#pragma once

#include "guest.h"

enum { MEDIA_REVISION = 17 };

typedef struct {
	const char* cdrom;
	const char* revision;
	bool pending, read_write, fork;
	const char* source;
	const char* backing;
	const char* error;
} GuestMedia;

bool guest_media_init(const GuestConfig* config);
void guest_media_discard(void);
void guest_media_prepare(const GuestConfig* config);
void guest_media_started(const GuestConfig* config);
void guest_media_lock(void);
void guest_media_unlock(void);
GuestMedia guest_media_locked(void);
bool guest_request_floppy(const char* file, const char* expected,
						  bool read_write, bool fork, char* receipt);
bool guest_request_cdrom(const char* file, const char* expected);
void guest_change_floppy(void);
void guest_change_cdrom(void);
void guest_media_poll(void);
