#include "machine-internal.h"

enum {
	KEY_LEFTCTRL = 29,
	KEY_RIGHTCTRL = 97,
	KEY_SYSRQ = 99,
	KEY_PAUSE = 119,
	PS2_SHIFT_PREFIXED = 0xE02A,
	PS2_PRINT_SCREEN = 0xE037,
	PS2_BREAK = 0xE046,
	PS2_PAUSE_PREFIXED = 0xE11D,
	PS2_NUM_LOCK = 0x45,
};

void machine_key(Machine* machine, int down, int code) {
	PS2KbdState* keyboard = machine->pc->kbd;
	if (code == KEY_LEFTCTRL || code == KEY_RIGHTCTRL) {
		const int side = code == KEY_LEFTCTRL ? 1 : 2;
		machine->ps2.control =
			down ? machine->ps2.control | side : machine->ps2.control & ~side;
	}
	if (code == KEY_SYSRQ) {
		ps2_put_keycode(keyboard, down,
						down ? PS2_SHIFT_PREFIXED : PS2_PRINT_SCREEN);
		ps2_put_keycode(keyboard, down,
						down ? PS2_PRINT_SCREEN : PS2_SHIFT_PREFIXED);
	} else if (code == KEY_PAUSE && down && machine->ps2.control) {
		ps2_put_keycode(keyboard, 1, PS2_BREAK);
		ps2_put_keycode(keyboard, 0, PS2_BREAK);
	} else if (code == KEY_PAUSE && down) {
		ps2_put_keycode(keyboard, 1, PS2_PAUSE_PREFIXED);
		ps2_put_keycode(keyboard, 1, PS2_NUM_LOCK);
		ps2_put_keycode(keyboard, 0, PS2_PAUSE_PREFIXED);
		ps2_put_keycode(keyboard, 0, PS2_NUM_LOCK);
	} else if (code != KEY_PAUSE) {
		ps2_put_keycode(keyboard, down, code);
	}
}

unsigned machine_leds(const Machine* machine) {
	return (unsigned)ps2_keyboard_leds(machine->pc->kbd);
}

void machine_mouse(Machine* machine, int dx, int dy, int dz, int buttons) {
	machine->ps2.buttons = buttons;
	ps2_mouse_event(machine->pc->mouse, dx, dy, dz, buttons);
}
