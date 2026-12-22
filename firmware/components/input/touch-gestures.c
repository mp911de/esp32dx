#include "touch-gestures.h"

#include <stdlib.h>

void input_touch_start(InputTouch* touch, InputSink sink,
					   InputTouchPlace* place) {
	*touch = (InputTouch){.sink = sink, .place = place};
}

static bool near(TouchContact a, TouchContact b, int distance) {
	return abs(a.x - b.x) <= distance && abs(a.y - b.y) <= distance;
}

static bool point(InputTouch* touch, TouchContact contact) {
	uint16_t across = 0;
	uint16_t down = 0;
	const bool on_picture = touch->place(contact.x, contact.y, &across, &down);
	if (on_picture || touch->gesture != GESTURE_NONE) {
		touch->pointing = touch->sink.point(touch->sink.context, across, down);
	}
	return on_picture;
}

static void press(InputTouch* touch, unsigned buttons) {
	const unsigned wanted = touch->pointing ? buttons : 0;
	if (wanted != touch->buttons) {
		touch->buttons = wanted;
		touch->sink.mouse(touch->sink.context, 0, 0, 0, wanted);
	}
}

void input_touch_cancel(InputTouch* touch, bool contact_down) {
	press(touch, 0);
	touch->release_at = 0;
	touch->tapped = false;
	touch->gesture = contact_down ? GESTURE_IGNORED : GESTURE_NONE;
}

static void click(InputTouch* touch, unsigned buttons, uint64_t now_us) {
	press(touch, buttons);
	touch->release_at = now_us + TOUCH_CLICK_US;
}

static void start(InputTouch* touch, TouchContact contact, uint64_t now_us) {
	const bool again = contact.fingers == 1 && touch->tapped &&
					   now_us - touch->tapped_at <= TOUCH_DOUBLE_TAP_US &&
					   near(contact, touch->target, TOUCH_SAME_PLACE);
	const TouchContact target = again ? touch->target : contact;
	touch->tapped = false;
	uint16_t across = 0, down = 0;
	if ((again && !touch->place(contact.x, contact.y, &across, &down)) ||
		!point(touch, target)) {
		touch->gesture = GESTURE_IGNORED;
		return;
	}
	touch->start = contact;
	touch->target = target;
	touch->started_at = now_us;
	touch->gesture =
		contact.fingers > 1 ? GESTURE_TWO_FINGERS : GESTURE_STARTED;
}

static void tapped(InputTouch* touch, uint64_t now_us) {
	touch->tapped = true;
	touch->tapped_at = now_us;
	touch->gesture = GESTURE_NONE;
}

static void drag(InputTouch* touch, TouchContact contact) {
	if (contact.fingers == 0) {
		press(touch, 0);
		touch->gesture = GESTURE_NONE;
	} else if (!near(contact, touch->target, 0)) {
		touch->target = contact;
		(void)point(touch, contact);
	}
}

static void single(InputTouch* touch, TouchContact contact, uint64_t now_us) {
	const bool held = touch->gesture == GESTURE_HELD;
	if (contact.fingers == 0) {
		if (held) {
			press(touch, 0);
		} else {
			click(touch, TOUCH_LEFT, now_us);
		}
		tapped(touch, now_us);
	} else if (contact.fingers > 1) {
		press(touch, 0);
		touch->gesture = GESTURE_TWO_FINGERS;
	} else if (!near(contact, touch->start, TOUCH_STILL)) {
		press(touch, TOUCH_LEFT);
		touch->gesture = GESTURE_DRAG;
		drag(touch, contact);
	} else if (!held && now_us - touch->started_at >= TOUCH_SECOND_FINGER_US) {
		press(touch, TOUCH_LEFT);
		touch->gesture = GESTURE_HELD;
	}
}

void input_touch_report(InputTouch* touch, TouchContact contact,
						uint64_t now_us) {
	if (touch->release_at != 0 &&
		(contact.fingers != 0 || now_us >= touch->release_at)) {
		touch->release_at = 0;
		press(touch, 0);
	}
	switch (touch->gesture) {
		case GESTURE_NONE:
			if (contact.fingers != 0) {
				start(touch, contact, now_us);
			}
			break;
		case GESTURE_STARTED:
		case GESTURE_HELD:
			single(touch, contact, now_us);
			break;
		case GESTURE_DRAG:
			drag(touch, contact);
			break;
		case GESTURE_TWO_FINGERS:
			if (contact.fingers == 0) {
				click(touch, TOUCH_RIGHT, now_us);
				touch->gesture = GESTURE_NONE;
			}
			break;
		case GESTURE_IGNORED:
			if (contact.fingers == 0) {
				touch->gesture = GESTURE_NONE;
			}
			break;
	}
}
