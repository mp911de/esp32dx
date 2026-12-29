#include "input-queue.h"

static bool before(unsigned a, unsigned b) { return (int)(a - b) < 0; }

static InputMessage* message_at(const InputQueue* queue, unsigned index) {
	return &queue->messages[index % INPUT_SLOTS];
}

InputMessage* input_queue_draft(InputQueue* queue) {
	return message_at(queue, atomic_load(&queue->added));
}

bool input_queue_add(InputQueue* queue) {
	const unsigned added = atomic_load(&queue->added);
	const unsigned answered = atomic_load(&queue->answered);
	const unsigned cancelled = atomic_load(&queue->cancelled);
	const unsigned oldest = before(answered, cancelled) ? cancelled : answered;
	if (added - oldest >= INPUT_MESSAGES ||
		added - answered >= INPUT_SLOTS - 2) {
		return false;
	}
	atomic_store(&queue->added, added + 1);
	return true;
}

void input_queue_cancel(InputQueue* queue) {
	const unsigned added = atomic_load(&queue->added);
	const unsigned cancelled = atomic_load(&queue->cancelled);
	if (added == cancelled &&
		before(atomic_load(&queue->finished), cancelled)) {
		return;
	}
	InputMessage* const marker = input_queue_draft(queue);
	marker->id = 0;
	marker->count = 0;
	atomic_store(&queue->cancelled, added + 1);
	atomic_store(&queue->added, added + 1);
}

void input_queue_close(InputQueue* queue) {
	input_queue_cancel(queue);
	queue->muted = atomic_load(&queue->added);
}

bool input_queue_answers(const InputQueue* queue) {
	return atomic_load(&queue->finished) != atomic_load(&queue->answered);
}

const InputMessage* input_queue_answer(InputQueue* queue) {
	while (input_queue_answers(queue)) {
		const unsigned index = atomic_fetch_add(&queue->answered, 1);
		const InputMessage* message = message_at(queue, index);
		if (!before(index, queue->muted) && message->id != 0) {
			return message;
		}
	}
	return NULL;
}

static void publish(InputQueue* queue) {
	queue->step = 0;
	queue->started = false;
	atomic_store(&queue->finished, queue->next);
}

static void drop(InputQueue* queue, unsigned limit, const char* reason) {
	for (; before(queue->next, limit); queue->next++) {
		message_at(queue, queue->next)->error = reason;
	}
	queue->releasing = true;
}

void input_queue_stop(InputQueue* queue, const char* reason) {
	drop(queue, atomic_load(&queue->added), reason);
	queue->placed = false;
}

static bool set_buttons(InputQueue* queue, const InputPort* port,
						unsigned buttons) {
	if (buttons != queue->buttons && !port->mouse(0, 0, 0, buttons)) {
		return false;
	}
	queue->buttons = buttons;
	return true;
}

static bool set_key(InputQueue* queue, const InputPort* port, unsigned code,
					bool down) {
	uint8_t* const held = &queue->held[code / 8];
	const unsigned bit = 1U << (code % 8);
	if (!down && (*held & bit) == 0) {
		return true;
	}
	if (!port->key((int)code, down)) {
		return false;
	}
	*held = (uint8_t)(down ? *held | bit : *held & ~bit);
	return true;
}

static bool release(InputQueue* queue, const InputPort* port) {
	if (!set_buttons(queue, port, 0)) {
		return false;
	}
	for (unsigned code = 1; code <= INPUT_CODE_MAX; code++) {
		if (!set_key(queue, port, code, false)) {
			return false;
		}
	}
	return true;
}

static bool change(InputQueue* queue, const InputPort* port,
				   const InputStep* step, unsigned index, bool down) {
	if (step->buttons != 0) {
		return set_buttons(queue, port,
						   down ? queue->buttons | step->buttons
								: queue->buttons & ~(unsigned)step->buttons);
	}
	return set_key(queue, port, step->codes[index], down);
}

static InputResult hold(InputQueue* queue, const InputPort* port,
						const InputStep* step) {
	for (; queue->index < step->count; queue->index++) {
		if (!change(queue, port, step, queue->index,
					step->kind == INPUT_STEP_DOWN)) {
			return INPUT_LATER;
		}
	}
	return INPUT_TAKEN;
}

static InputResult press(InputQueue* queue, const InputPort* port,
						 const InputStep* step, uint64_t now_us) {
	while (now_us >= queue->due_us) {
		if (!queue->lifting) {
			for (; queue->index < step->count; queue->index++) {
				if (!change(queue, port, step, queue->index, true)) {
					return INPUT_LATER;
				}
			}
			queue->lifting = true;
			queue->due_us = now_us + step->hold_ms * 1000ULL;
			continue;
		}
		for (; queue->index > 0; queue->index--) {
			if (!change(queue, port, step, queue->index - 1, false)) {
				return INPUT_LATER;
			}
		}
		if (++queue->round == step->repeat) {
			return INPUT_TAKEN;
		}
		queue->lifting = false;
		queue->due_us = now_us + step->interval_ms * 1000ULL;
	}
	return INPUT_LATER;
}

static int part(int from, int to, uint64_t elapsed_us, uint64_t over_us) {
	return elapsed_us >= over_us
			   ? to
			   : from + (int)((int64_t)(to - from) * (int64_t)elapsed_us /
							  (int64_t)over_us);
}

static InputResult move(InputQueue* queue, const InputPort* port,
						const InputStep* step, uint64_t now_us) {
	const uint64_t elapsed_us = now_us - queue->began_us;
	const uint64_t over_us = step->over_ms * 1000ULL;
	const int x = part(0, step->x, elapsed_us, over_us);
	const int y = part(0, step->y, elapsed_us, over_us);
	if (x != queue->moved_x || y != queue->moved_y) {
		if (!port->mouse(x - queue->moved_x, y - queue->moved_y, 0,
						 queue->buttons)) {
			return INPUT_LATER;
		}
		queue->moved_x = x;
		queue->moved_y = y;
		queue->placed = false;
	}
	return elapsed_us >= over_us ? INPUT_TAKEN : INPUT_LATER;
}

static InputResult point(InputQueue* queue, const InputPort* port,
						 const InputStep* step, uint64_t now_us) {
	const uint64_t elapsed_us = now_us - queue->began_us;
	const uint64_t over_us = step->over_ms * 1000ULL;
	const int x = part(queue->from_x, step->x, elapsed_us, over_us);
	const int y = part(queue->from_y, step->y, elapsed_us, over_us);
	if (queue->round == 0 || x != queue->at_x || y != queue->at_y) {
		const InputResult result = port->point(x, y);
		if (result != INPUT_TAKEN) {
			return result;
		}
		queue->round = 1;
		queue->placed = true;
		queue->at_x = x;
		queue->at_y = y;
	}
	return elapsed_us >= over_us ? INPUT_TAKEN : INPUT_LATER;
}

static void start(InputQueue* queue, const InputStep* step, uint64_t now_us) {
	queue->started = true;
	queue->lifting = false;
	queue->index = queue->round = 0;
	queue->began_us = queue->due_us = now_us;
	queue->moved_x = queue->moved_y = 0;
	queue->from_x = queue->placed ? queue->at_x : step->x;
	queue->from_y = queue->placed ? queue->at_y : step->y;
}

static InputResult advance(InputQueue* queue, const InputPort* port,
						   const InputStep* step, uint64_t now_us) {
	if (!queue->started) {
		start(queue, step, now_us);
	}
	switch ((InputStepKind)step->kind) {
		case INPUT_STEP_PRESS:
			return press(queue, port, step, now_us);
		case INPUT_STEP_MOVE:
			return move(queue, port, step, now_us);
		case INPUT_STEP_POINT:
			return point(queue, port, step, now_us);
		case INPUT_STEP_WHEEL:
			return step->wheel == 0 ||
						   port->mouse(0, 0, step->wheel, queue->buttons)
					   ? INPUT_TAKEN
					   : INPUT_LATER;
		case INPUT_STEP_DOWN:
		case INPUT_STEP_UP:
			break;
	}
	return hold(queue, port, step);
}

static bool finish_message(InputQueue* queue, const InputPort* port,
						   uint64_t now_us) {
	InputMessage* message = message_at(queue, queue->next);
	InputResult result = INPUT_TAKEN;
	while (result == INPUT_TAKEN && queue->step < message->count) {
		result = advance(queue, port, &message->steps[queue->step], now_us);
		if (result == INPUT_LATER) {
			return false;
		}
		queue->step++;
		queue->started = false;
	}
	message->error = result == INPUT_TAKEN ? NULL
					 : result == INPUT_OUTSIDE
						 ? "The point is outside the Guest picture."
						 : "The Guest mouse takes relative movement only.";
	queue->next++;
	publish(queue);
	return true;
}

void input_queue_run(InputQueue* queue, const InputPort* port,
					 uint64_t now_us) {
	const unsigned cancelled = atomic_load(&queue->cancelled);
	if (before(queue->next, cancelled)) {
		drop(queue, cancelled, "Cancelled.");
	}
	if (queue->releasing) {
		if (!release(queue, port)) {
			return;
		}
		queue->releasing = false;
		publish(queue);
	}
	while (before(queue->next, atomic_load(&queue->added)) &&
		   finish_message(queue, port, now_us)) {
	}
}
