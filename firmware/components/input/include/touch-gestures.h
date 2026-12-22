#ifndef ESP386DX_TOUCH_GESTURES_H
#define ESP386DX_TOUCH_GESTURES_H

#include "input.h"

enum {
	TOUCH_LEFT = 1,
	TOUCH_RIGHT = 2,
	TOUCH_STILL = 20,
	TOUCH_SAME_PLACE = 48,
	TOUCH_SECOND_FINGER_US = 250000,
	TOUCH_CLICK_US = 60000,
	TOUCH_DOUBLE_TAP_US = 500000,
};

typedef struct {
	unsigned fingers;
	int x;
	int y;
} TouchContact;

typedef bool InputTouchPlace(int x, int y, uint16_t* across, uint16_t* down);

typedef enum {
	GESTURE_NONE,
	GESTURE_STARTED,
	GESTURE_HELD,
	GESTURE_DRAG,
	GESTURE_TWO_FINGERS,
	GESTURE_IGNORED
} TouchGesture;

typedef struct {
	InputSink sink;
	InputTouchPlace* place;
	TouchGesture gesture;
	TouchContact start;
	TouchContact target;
	uint64_t started_at;
	uint64_t release_at;
	uint64_t tapped_at;
	bool tapped;
	bool pointing;
	unsigned buttons;
} InputTouch;

void input_touch_start(InputTouch* touch, InputSink sink,
					   InputTouchPlace* place);
void input_touch_cancel(InputTouch* touch, bool contact_down);
void input_touch_report(InputTouch* touch, TouchContact contact,
						uint64_t now_us);

#endif
