#ifndef ESP386DX_INPUT_H
#define ESP386DX_INPUT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	INPUT_BOOT_KEYS = 6,
	INPUT_REPEAT_DELAY_US = 500000,
	INPUT_REPEAT_PERIOD_US = 91743,
	INPUT_MOUSE_PERIOD_US = 10000,
	INPUT_MOUSE_BUTTONS = 3,
	INPUT_SOURCE_USB = 0,
	INPUT_SOURCE_SERVICE = 1,
	INPUT_SOURCE_RADIO = 2,
};

typedef void InputKey(void* context, int code, bool down);
typedef void InputMove(void* context, int dx, int dy, int wheel,
					   unsigned buttons);

typedef struct {
	InputKey* key;
	InputMove* mouse;
	void* context;
} InputSink;

typedef enum {
	INPUT_PROTOCOL_BOOT,
	INPUT_PROTOCOL_PENDING,
	INPUT_PROTOCOL_OTHER
} InputProtocol;

typedef struct {
	InputSink sink;
	InputProtocol protocol;
	uint8_t modifiers;
	uint8_t keys[INPUT_BOOT_KEYS];
	int repeat_code;
	uint64_t repeat_at;
} InputKeyboard;

typedef struct {
	uint16_t offset;
	uint8_t size;
	bool is_signed;
} InputField;

typedef struct {
	uint8_t report_id;
	uint8_t button_count;
	uint16_t buttons[INPUT_MOUSE_BUTTONS];
	InputField x;
	InputField y;
	InputField wheel;
	uint16_t bits;
} InputMouseLayout;

typedef struct {
	InputSink sink;
	InputMouseLayout layout;
	int dx;
	int dy;
	int wheel;
	unsigned buttons;
	bool moved;
	uint64_t sent_at;
} InputMouse;

extern const InputMouseLayout input_boot_mouse;

void input_held_start(void);
void input_held_key(unsigned source, InputKey* key, void* context, int code,
					bool down);

int input_usage_code(uint8_t usage);
void input_keyboard_start(InputKeyboard* keyboard, InputSink sink);
void input_keyboard_protocol(InputKeyboard* keyboard, InputProtocol protocol);
bool input_keyboard_report(InputKeyboard* keyboard, const uint8_t* report,
						   size_t length, uint64_t now_us);
void input_keyboard_poll(InputKeyboard* keyboard, uint64_t now_us);
void input_keyboard_release(InputKeyboard* keyboard);
uint8_t input_keyboard_leds(unsigned ps2_leds);

bool input_mouse_layout(InputMouseLayout* layout, const uint8_t* descriptor,
						size_t length);
void input_mouse_start(InputMouse* mouse, InputSink sink,
					   const InputMouseLayout* layout);
void input_mouse_report(InputMouse* mouse, const uint8_t* report, size_t length,
						uint64_t now_us);
void input_mouse_poll(InputMouse* mouse, uint64_t now_us);
void input_mouse_release(InputMouse* mouse);

#endif
