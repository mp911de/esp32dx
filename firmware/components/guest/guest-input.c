#include "guest-input.h"

#include "boot.h"
#include "guest-runtime.h"
#include "input-queue.h"
#include "input.h"
#include "service.h"

enum { EVENT_GAP_US = 10000, SCALE = 65536 };

static uint64_t event_due_us;

static bool running(void) {
	return atomic_load(&guest.state) == MACHINE_RUNNING;
}

static bool send_event(Event event) {
	if (machine_clock_us() < event_due_us ||
		uxQueueMessagesWaiting(guest.events) != 0 ||
		xQueueSend(guest.events, &event, 0) != pdTRUE) {
		return false;
	}
	event_due_us = machine_clock_us() + EVENT_GAP_US;
	return true;
}

static bool send_key(int code, bool down) {
	return send_event((Event){.kind = EVENT_KEY,
							  .key = {.code = (int16_t)code, .down = down}});
}

static bool send_mouse(int dx, int dy, int wheel, unsigned buttons) {
	return send_event((Event){.kind = EVENT_MOUSE,
							  .mouse = {.dx = (int16_t)dx,
										.dy = (int16_t)dy,
										.wheel = (int16_t)wheel},
							  .buttons = (uint8_t)buttons});
}

static bool key(int code, bool down) {
	return input_try_key_event(INPUT_SOURCE_QUEUE, send_key, code, down);
}

static bool mouse(int dx, int dy, int wheel, unsigned buttons) {
	return (!running() || machine_mouse_ready(guest.machine)) &&
		   input_try_mouse_event(INPUT_SOURCE_QUEUE, send_mouse, dx, dy, wheel,
								 buttons);
}

static uint16_t scale(int pixel, unsigned int length) {
	return (uint16_t)(((unsigned)pixel * SCALE + SCALE / 2) / length);
}

static InputResult point(int x, int y) {
	if (!running() || !machine_takes_points(guest.machine)) {
		return INPUT_RELATIVE_ONLY;
	}
	const FramebufferView* picture = &guest.settings.framebuffer->shown;
	if ((unsigned)x >= picture->width || (unsigned)y >= picture->height) {
		return INPUT_OUTSIDE;
	}
	const Event event = {.kind = EVENT_POINT,
						 .point = {.x = scale(x, picture->width),
								   .y = scale(y, picture->height)}};
	return machine_mouse_ready(guest.machine) && send_event(event)
			   ? INPUT_TAKEN
			   : INPUT_LATER;
}

static uint64_t input_clock(void) {
	static uint64_t total_us;
	static uint64_t last_us;
	static bool last_guest;
	uint64_t now_us = 0;
	const bool from_guest = running() && machine_guest_us(&now_us) != 0;
	if (!from_guest) {
		now_us = machine_clock_us();
	}
	if (from_guest == last_guest && now_us > last_us) {
		total_us += now_us - last_us;
	}
	last_us = now_us;
	last_guest = from_guest;
	return total_us;
}

void guest_input_step(void) {
	static const InputPort port = {.key = key, .mouse = mouse, .point = point};
	service_input_run(&port, boot_visible() || running(), input_clock());
}
