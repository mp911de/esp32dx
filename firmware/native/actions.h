#ifndef ESP386DX_NATIVE_ACTIONS_H
#define ESP386DX_NATIVE_ACTIONS_H

#include "screen.h"

enum { MAX_ACTIONS = 256, MAX_EVENTS = 1024 };

typedef enum {
	ACTION_NONE,
	ACTION_TYPE,
	ACTION_CD,
	ACTION_FLOPPY,
	ACTION_CAPTURE,
	ACTION_MOUSE
} ActionKind;

typedef struct {
	const char* after;
	int exact;
	const char* value;
	ActionKind kind;
	uint64_t delay_us;
	uint64_t at_us;
	int mouse[4];
	int events[MAX_EVENTS];
	size_t event_count;
} Action;

typedef struct {
	PCConfig config;
	const char* expect;
	int expect_line;
	const char* screenshot;
	const char* dump_memory;
	int run_for;
	int boot_order;
	const char* absent;
	Action actions[MAX_ACTIONS];
	size_t action_count;
	const char* key_after;
	int scan_codes[32];
	size_t key_count;
	int german;
	unsigned long timeout;
	const char* wav;
	const char* sound_trace;
	unsigned int audio_frames;
} Options;

typedef struct {
	const Options* options;
	PC* pc;
	uint32_t* pixels;
	TextScreen* screen;
	size_t action_index;
	size_t action_event;
	uint64_t action_key_at;
	int keys_started;
	size_t key_event;
	uint64_t next_key_at;
	int mouse_buttons;
} Actions;

int options_parse(Options* options, int argc, char** argv);
int actions_run(Actions* actions, uint64_t elapsed);

#endif
