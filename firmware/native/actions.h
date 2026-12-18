#ifndef ESP386DX_NATIVE_ACTIONS_H
#define ESP386DX_NATIVE_ACTIONS_H

#include "input.h"
#include "machine.h"
#include "text-screen.h"

enum { MAX_ACTIONS = 256, MAX_EVENTS = 1024 };

typedef enum {
	ACTION_NONE,
	ACTION_TYPE,
	ACTION_CD,
	ACTION_CD_IN_READ,
	ACTION_FLOPPY,
	ACTION_CAPTURE,
	ACTION_MOUSE,
	ACTION_HID_KEYBOARD,
	ACTION_HID_MOUSE
} ActionKind;

typedef struct {
	const char* after;
	int pixel;
	uint16_t colour;
	int tone_divisor;
	unsigned dma_channel;
	unsigned dma_bytes;
	int exact;
	const char* value;
	ActionKind kind;
	uint64_t delay_us;
	uint64_t at_us;
	uint64_t every_us;
	int mouse[4];
	int read[3];
	int events[MAX_EVENTS];
	size_t event_count;
} Action;

typedef struct {
	MachineConfig machine;
	int reset_on_stop;
	int end_on_shutdown;
	const char* expect;
	int expect_line;
	const char* screenshot;
	const char* dump_memory;
	int run_for;
	unsigned long unsupported_sound;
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
	InputMouseLayout mouse_layout;
} Options;

typedef struct {
	const Options* options;
	Machine* machine;
	uint16_t* pixels;
	TextScreen* screen;
	size_t action_index;
	size_t action_event;
	uint64_t action_key_at;
	int keys_started;
	size_t key_event;
	uint64_t next_key_at;
	InputKeyboard keyboard;
	InputMouse mouse;
	const Action* hid;
	const char* hid_next;
	unsigned long hid_left;
	unsigned leds;
	const Action* in_read;
	int failed;
} Actions;

int options_parse(Options* options, int argc, char** argv);
int actions_run(Actions* actions, uint64_t elapsed);
void actions_start(Actions* actions);
int actions_input(Actions* actions, uint64_t elapsed);

#endif
