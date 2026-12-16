#ifndef GUEST_TEXT_REQUEST_H
#define GUEST_TEXT_REQUEST_H
#include <stdatomic.h>

#include "machine.h"
static inline bool guest_serve_text_request(
	Machine* machine, _Atomic(struct TextScreen*)* request) {
	struct TextScreen* screen = atomic_exchange(request, NULL);
	if (screen == NULL) {
		return false;
	}
	machine_capture_text(machine, screen);
	return true;
}
#endif
