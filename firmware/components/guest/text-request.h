#ifndef GUEST_TEXT_REQUEST_H
#define GUEST_TEXT_REQUEST_H
#include <stdatomic.h>

#include "machine.h"
static inline bool guest_serve_text_request(
	Machine* machine, _Atomic(struct TextScreen*)* request) {
	if (!atomic_load(request) ||
		!framebuffer_draw_begin(machine_framebuffer(machine))) {
		return false;
	}
	struct TextScreen* screen = atomic_exchange(request, NULL);
	machine_finish_text_capture(machine, screen);
	return screen != NULL;
}
#endif
