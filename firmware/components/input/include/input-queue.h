#pragma once

#include <stdatomic.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum {
	INPUT_TEXT = 4096,
	INPUT_STEPS = 64,
	INPUT_CODES = 16,
	INPUT_MESSAGES = 8,
	INPUT_SLOTS = INPUT_MESSAGES + 4,
	INPUT_CODE_MAX = 255,
	INPUT_BUTTONS_MAX = 7
};

typedef enum {
	INPUT_STEP_PRESS,
	INPUT_STEP_DOWN,
	INPUT_STEP_UP,
	INPUT_STEP_MOVE,
	INPUT_STEP_POINT,
	INPUT_STEP_WHEEL
} InputStepKind;

typedef struct {
	uint8_t kind;
	uint8_t buttons : 3;
	uint8_t count : 5;
	uint16_t repeat;
	uint16_t hold_ms;
	uint16_t interval_ms;
	union {
		uint8_t codes[INPUT_CODES];
		struct {
			int16_t x;
			int16_t y;
			int16_t wheel;
			uint16_t over_ms;
		};
	};
} InputStep;

typedef struct {
	uint64_t id;
	const char* error;
	unsigned count;
	InputStep steps[INPUT_STEPS];
} InputMessage;

typedef enum {
	INPUT_REQUEST_STEPS,
	INPUT_REQUEST_CANCEL,
	INPUT_REQUEST_INVALID
} InputRequest;

typedef enum {
	INPUT_TAKEN,
	INPUT_LATER,
	INPUT_RELATIVE_ONLY,
	INPUT_OUTSIDE
} InputResult;

typedef struct InputPort {
	bool (*key)(int code, bool down);
	bool (*mouse)(int dx, int dy, int wheel, unsigned buttons);
	InputResult (*point)(int x, int y);
} InputPort;

typedef struct {
	InputMessage* messages;
	atomic_uint added;
	atomic_uint finished;
	atomic_uint cancelled;
	atomic_uint answered;
	unsigned muted;
	unsigned next;
	unsigned step;
	bool releasing;
	bool started;
	bool lifting;
	bool placed;
	unsigned index;
	unsigned round;
	uint64_t began_us;
	uint64_t due_us;
	int moved_x;
	int moved_y;
	int from_x;
	int from_y;
	int at_x;
	int at_y;
	unsigned buttons;
	uint8_t held[(INPUT_CODE_MAX + 8) / 8];
} InputQueue;

InputRequest input_message_read(InputMessage* message, const char* text,
								size_t length);

InputMessage* input_queue_draft(InputQueue* queue);
bool input_queue_add(InputQueue* queue);
void input_queue_cancel(InputQueue* queue);
void input_queue_close(InputQueue* queue);
const InputMessage* input_queue_answer(InputQueue* queue);
bool input_queue_answers(const InputQueue* queue);

void input_queue_stop(InputQueue* queue, const char* reason);
void input_queue_run(InputQueue* queue, const InputPort* port, uint64_t now_us);
