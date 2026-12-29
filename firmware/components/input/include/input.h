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
	INPUT_MEDIA_MATCHES = 32,
	INPUT_SOURCE_USB = 0,
	INPUT_SOURCE_SERVICE = 1,
	INPUT_SOURCE_TOUCH = 2,
	INPUT_SOURCE_QUEUE = 3,
	INPUT_SOURCE_RADIO = 4,
};

typedef void InputKey(void* context, int code, bool down);
typedef void InputMove(void* context, int dx, int dy, int wheel,
					   unsigned buttons);
typedef bool InputTryKey(int code, bool down);
typedef bool InputTryMove(int dx, int dy, int wheel, unsigned buttons);
typedef bool InputPoint(void* context, uint16_t x, uint16_t y);

typedef enum {
	INPUT_BRIGHTNESS_UP,
	INPUT_BRIGHTNESS_DOWN,
	INPUT_VOLUME_UP,
	INPUT_VOLUME_DOWN,
	INPUT_MUTE,
	INPUT_EJECT,
	INPUT_MEDIA_KEYS
} InputMediaKey;

typedef void InputMediaPress(InputMediaKey key);

typedef struct {
	InputKey* key;
	InputMove* mouse;
	InputPoint* point;
	InputMediaPress* media;
	void* context;
} InputSink;

typedef struct {
	uint16_t offset;
	uint16_t value;
	uint8_t size;
	uint8_t report_id;
	uint8_t key;
} InputMediaMatch;

typedef struct {
	bool numbered;
	bool typing;
	uint8_t typing_report;
	uint8_t typing_keys;
	uint8_t mute_usage;
	uint8_t count;
	InputMediaMatch matches[INPUT_MEDIA_MATCHES];
} InputMediaLayout;

typedef struct {
	InputMediaPress* press;
	InputMediaLayout layout;
	unsigned held;
	InputMediaKey repeat;
	uint64_t repeat_at;
} InputMedia;

typedef enum {
	INPUT_PROTOCOL_BOOT,
	INPUT_PROTOCOL_REPORT,
	INPUT_PROTOCOL_PENDING,
	INPUT_PROTOCOL_OTHER
} InputProtocol;

typedef enum {
	INPUT_KEYBOARD_PLAIN,
	INPUT_KEYBOARD_APPLE,
	INPUT_KEYBOARD_MEDIA
} InputKeyboardType;

typedef struct {
	uint16_t vendor;
	uint16_t product;
	const uint8_t* descriptor;
	size_t length;
} InputDevice;

typedef struct {
	InputKeyboardType type;
	InputProtocol protocol;
	const char* reason;
	InputMediaLayout layout;
} InputKeyboardSetup;

typedef struct {
	InputSink sink;
	InputProtocol protocol;
	uint8_t modifiers;
	uint8_t keys[INPUT_BOOT_KEYS];
	uint8_t media_usages[INPUT_BOOT_KEYS];
	InputMedia media;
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

void input_key_state_init(void);
void input_merge_key_event(unsigned source, InputKey* key, void* context,
						   int code, bool down);
void input_merge_mouse_event(unsigned source, InputMove* move, void* context,
							 int dx, int dy, int wheel, unsigned buttons);
bool input_try_key_event(unsigned source, InputTryKey* key, int code,
						 bool down);
bool input_try_mouse_event(unsigned source, InputTryMove* move, int dx, int dy,
						   int wheel, unsigned buttons);

void input_keyboard_start(InputKeyboard* keyboard, InputSink sink);
void input_keyboard_protocol(InputKeyboard* keyboard, InputProtocol protocol);
bool input_keyboard_report(InputKeyboard* keyboard, const uint8_t* report,
						   size_t length, uint64_t now_us);
void input_keyboard_detect(InputKeyboardSetup* setup,
						   const InputDevice* device);
const char* input_keyboard_type_name(InputKeyboardType type);
void input_keyboard_layout(InputKeyboard* keyboard,
						   const InputMediaLayout* layout);
bool input_keyboard_full_report(InputKeyboard* keyboard, uint8_t report_id,
								const uint8_t* report, size_t length,
								uint64_t now_us);
void input_keyboard_repeat(InputKeyboard* keyboard, uint64_t now_us);
void input_keyboard_release(InputKeyboard* keyboard);
uint8_t input_keyboard_leds(unsigned ps2_leds);

bool input_media_layout(InputMediaLayout* layout, const uint8_t* descriptor,
						size_t length);
void input_media_start(InputMedia* media, InputMediaPress* press,
					   const InputMediaLayout* layout);
void input_media_report(InputMedia* media, uint8_t report_id,
						const uint8_t* report, size_t length, uint64_t now_us);
void input_media_hold(InputMedia* media, InputMediaKey key, bool down,
					  uint64_t now_us);
bool input_media_fn(const InputMedia* media);
void input_media_repeat(InputMedia* media, uint64_t now_us);
void input_media_release(InputMedia* media);

bool input_mouse_layout(InputMouseLayout* layout, const uint8_t* descriptor,
						size_t length);
void input_mouse_start(InputMouse* mouse, InputSink sink,
					   const InputMouseLayout* layout);
void input_mouse_report(InputMouse* mouse, const uint8_t* report, size_t length,
						uint64_t now_us);
void input_mouse_poll(InputMouse* mouse, uint64_t now_us);
void input_mouse_release(InputMouse* mouse);

#endif
