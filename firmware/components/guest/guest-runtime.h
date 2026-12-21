#pragma once

#include <stdatomic.h>

#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "guest.h"
#include "machine.h"
#include "text-screen.h"

typedef enum {
	EVENT_KEY,
	EVENT_MOUSE,
	EVENT_POINT,
	EVENT_RESET,
	EVENT_FLOPPY,
	EVENT_CDROM
} EventKind;

typedef struct {
	uint8_t kind;
	uint8_t buttons;
	union {
		struct {
			int16_t code;
			bool down;
		} key;
		struct {
			int16_t dx, dy, wheel;
		} mouse;
		struct {
			uint16_t x, y;
		} point;
	};
} Event;

typedef struct {
	Machine* machine;
	MachineConfig settings;
	const char* media_root;
	_Atomic(TextScreen*) text_request;
	QueueHandle_t events;
	SemaphoreHandle_t text_user, text_done;
	atomic_int state;
	atomic_bool led_lit, counting, takes_points;
	atomic_uint led_accesses, screen_presses;
	_Atomic uint64_t clocks;
} GuestRuntime;

extern GuestRuntime guest;
