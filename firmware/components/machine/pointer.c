#include <string.h>

#include "machine-internal.h"

enum {
	CALL_MAGIC = 0x564D5868,
	CALL_VERSION = 10,
	CALL_DATA = 39,
	CALL_STATUS = 40,
	CALL_COMMAND = 41,
	COMMAND_ENABLE = 0x45414552,
	COMMAND_DISABLE = 0xF5,
	COMMAND_RELATIVE = 0x4C455252,
	COMMAND_ABSOLUTE = 0x53424152,
	PROTOCOL_VERSION = 6,
	PACKET_WORDS = 4,
	PACKET_RELATIVE = 0x10000,
	EAX = 0,
	ECX = 1,
	EDX = 2,
	EBX = 3,
	READ_WAIT_US = 200000
};

static const uint32_t NO_ANSWER = UINT32_MAX;
static const uint32_t DEVICE_OFF = 0xFFFF0000;

static void answer(CPUI386* cpu, uint32_t ebx, uint32_t ecx, uint32_t edx) {
	cpui386_set_gpr(cpu, EBX, ebx);
	cpui386_set_gpr(cpu, ECX, ecx);
	cpui386_set_gpr(cpu, EDX, edx);
}

static uint32_t next_packet(MachinePointer* pointer, CPUI386* cpu) {
	pointer->unread = false;
	if (pointer->placed) {
		pointer->placed = false;
		answer(cpu, pointer->x, pointer->y, 0);
		return 0;
	}
	answer(cpu, (uint32_t)pointer->dx, (uint32_t)pointer->dy,
		   (uint32_t)pointer->dz);
	pointer->dx = pointer->dy = pointer->dz = 0;
	return PACKET_RELATIVE;
}

static uint32_t pointer_call(void* context) {
	Machine* machine = context;
	MachinePointer* pointer = &machine->pointer;
	CPUI386* cpu = machine->pc->cpu;
	CPUI386_State state;
	cpui386_get_state(cpu, &state);
	if (state.gpr[EAX] != CALL_MAGIC) {
		return NO_ANSWER;
	}
	switch (state.gpr[ECX] & 0xFFFF) {
		case CALL_VERSION:
			cpui386_set_gpr(cpu, EBX, CALL_MAGIC);
			return PROTOCOL_VERSION;
		case CALL_STATUS:
			return pointer->mode == POINTER_OFF     ? DEVICE_OFF
				   : pointer->mode == POINTER_READY ? 0
													: PACKET_WORDS;
		case CALL_DATA:
			return pointer->mode == POINTER_ABSOLUTE &&
						   state.gpr[EBX] == PACKET_WORDS
					   ? next_packet(pointer, cpu)
					   : DEVICE_OFF;
		case CALL_COMMAND:
			if (state.gpr[EBX] == COMMAND_ABSOLUTE) {
				*pointer = (MachinePointer){.mode = POINTER_ABSOLUTE,
											.buttons = machine->ps2.buttons};
			} else if (state.gpr[EBX] == COMMAND_ENABLE ||
					   state.gpr[EBX] == COMMAND_RELATIVE) {
				pointer->mode = POINTER_READY;
			} else if (state.gpr[EBX] == COMMAND_DISABLE) {
				pointer->mode = POINTER_OFF;
			}
			return state.gpr[EAX];
		default:
			return NO_ANSWER;
	}
}

void pointer_attach(Machine* machine) {
	machine->pc->vmport_data = machine;
	machine->pc->vmport = pointer_call;
}

bool machine_takes_points(const Machine* machine) {
	return machine->pointer.mode == POINTER_ABSOLUTE;
}

bool machine_mouse_ready(const Machine* machine) {
	return !machine_takes_points(machine) ||
		   machine->pointer.count < POINTER_EVENTS;
}

static void add(MachinePointer* pointer, PointerEvent event) {
	PointerEvent* last =
		pointer->count > 0 ? &pointer->events[pointer->count - 1] : NULL;
	const bool moves_on = last != NULL && !last->pressed && !event.pressed &&
						  last->placed == event.placed;
	if (!moves_on && pointer->count < POINTER_EVENTS) {
		pointer->events[pointer->count++] = event;
		return;
	}
	if (event.placed) {
		last->placed = true;
		last->x = event.x;
		last->y = event.y;
	}
	last->dx += event.dx;
	last->dy += event.dy;
	last->dz += event.dz;
	last->buttons = event.buttons;
}

void pointer_step(Machine* machine) {
	MachinePointer* pointer = &machine->pointer;
	if (!machine_takes_points(machine)) {
		*pointer = (MachinePointer){.mode = pointer->mode,
									.buttons = machine->ps2.buttons};
	}
	if (pointer->unread &&
		machine_clock_us() - pointer->sent_us > READ_WAIT_US) {
		pointer->unread = false;
	}
	int nudge = 0;
	if (!pointer->unread && pointer->count > 0) {
		const PointerEvent event = pointer->events[0];
		pointer->count--;
		memmove(pointer->events, pointer->events + 1,
				pointer->count * sizeof(event));
		pointer->unread = true;
		pointer->sent_us = machine_clock_us();
		pointer->buttons = event.buttons;
		pointer->dx += event.dx;
		pointer->dy += event.dy;
		pointer->dz += event.dz;
		if (event.placed) {
			pointer->placed = true;
			pointer->x = event.x;
			pointer->y = event.y;
		}
		nudge = pointer->nudge = pointer->nudge > 0 ? -1 : 1;
	}
	ps2_mouse_event(machine->pc->mouse, nudge, 0, 0, pointer->buttons);
}

void machine_mouse(Machine* machine, int dx, int dy, int dz, int buttons) {
	const bool pressed = buttons != machine->ps2.buttons;
	machine->ps2.buttons = buttons;
	if (!machine_takes_points(machine)) {
		ps2_mouse_event(machine->pc->mouse, dx, dy, dz, buttons);
	} else if (pressed || dx != 0 || dy != 0 || dz != 0) {
		add(&machine->pointer, (PointerEvent){.pressed = pressed,
											  .dx = dx,
											  .dy = dy,
											  .dz = dz,
											  .buttons = buttons});
		pointer_step(machine);
	}
}

void machine_point(Machine* machine, uint16_t x, uint16_t y) {
	if (machine_takes_points(machine)) {
		add(&machine->pointer, (PointerEvent){.placed = true,
											  .x = x,
											  .y = y,
											  .buttons = machine->ps2.buttons});
		pointer_step(machine);
	}
}
