#include "machine-core.h"
#include "actions.h"

#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "report.h"
#include "text-match.h"

static int character_code(unsigned char character, int german) {
	if (german) {
		switch (character) {
			case 'y':
				return 44;
			case 'Y':
				return 256 + 44;
			case 'z':
				return 21;
			case 'Z':
				return 256 + 21;
			case '\\':
				return 512 + 12;
			case ':':
				return 256 + 52;
			case '-':
				return 53;
			case '/':
				return 256 + 8;
			case '=':
				return 256 + 11;
			case '>':
				return 256 + 86;
			case '<':
				return 86;
			case '_':
				return 256 + 53;
			case '?':
				return 256 + 12;
			default:
				break;
		}
	}
	int shift = character >= 'A' && character <= 'Z';
	if (shift) {
		character = (unsigned char)(character + ('a' - 'A'));
	}
	const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
	const int starts[] = {2, 16, 30, 44};
	for (size_t row = 0; row < sizeof(rows) / sizeof(rows[0]); row++) {
		const char* found = strchr(rows[row], character);
		if (found != NULL) {
			return starts[row] + (int)(found - rows[row]) + (shift ? 256 : 0);
		}
	}
	switch (character) {
		case '\r':
		case '\n':
			return 28;
		case ' ':
			return 57;
		case '\\':
			return 43;
		case '/':
			return 53;
		case '.':
			return 52;
		case ',':
			return 51;
		case '-':
			return 12;
		case '=':
			return 13;
		case ':':
			return 256 + 39;
		case '>':
			return 256 + 52;
		case '<':
			return 256 + 51;
		case '_':
			return 256 + 12;
		case '?':
			return 256 + 53;
		default:
			return 0;
	}
}

static int encode_type(Action* action, int german) {
	for (const unsigned char* text = (const unsigned char*)action->value; *text;
		 text++) {
		int code = character_code(*text, german);
		if (!code || action->event_count + 4 > MAX_EVENTS) {
			return 0;
		}
		if (code & 256) {
			action->events[action->event_count++] = 42;
		}
		if (code & 512) {
			action->events[action->event_count++] = 100;
		}
		action->events[action->event_count++] = code & 255;
		action->events[action->event_count++] = -(code & 255);
		if (code & 256) {
			action->events[action->event_count++] = -42;
		}
		if (code & 512) {
			action->events[action->event_count++] = -100;
		}
	}
	return action->event_count != 0;
}

enum { HID_REPORT_MAX = 64, HID_DESCRIPTOR_MAX = 512 };

static size_t hex_bytes(const char* text, const char* end, uint8_t* bytes,
						size_t capacity) {
	size_t count = 0;
	while (text < end) {
		unsigned value = 0;
		if (end - text < 2 || count == capacity ||
			sscanf(text, "%2x", &value) != 1 || !isxdigit((unsigned char)text[0]) ||
			!isxdigit((unsigned char)text[1])) {
			return 0;
		}
		bytes[count++] = (uint8_t)value;
		text += 2;
	}
	return count;
}

static const char* hid_token(const char* text, uint8_t* report, size_t* length,
							 unsigned long* count) {
	const char* end = text + strcspn(text, "*,");
	*length = hex_bytes(text, end, report, HID_REPORT_MAX);
	*count = 1;
	if (*end == '*') {
		char* after = NULL;
		errno = 0;
		*count = strtoul(end + 1, &after, 10);
		if (errno || after == end + 1 || *count < 1 || *count > 100000) {
			return NULL;
		}
		end = after;
	}
	if (*length == 0 || (*end != ',' && *end != '\0') ||
		(*end == ',' && end[1] == '\0')) {
		return NULL;
	}
	return *end == ',' ? end + 1 : end;
}

static int hid_valid(const char* text) {
	uint8_t report[HID_REPORT_MAX];
	size_t length = 0;
	unsigned long count = 0;
	do {
		text = hid_token(text, report, &length, &count);
	} while (text && *text);
	return text != NULL;
}

static int advance_code(const char** value, const char* end) {
	if (end == *value || (*end && (*end != ',' || !end[1]))) {
		return 0;
	}
	*value = *end ? end + 1 : end;
	return 1;
}

static void input_key(void* context, int code, bool down) {
	machine_key(context, down, code);
	printf("Input key: %d %s\n", code, down ? "down" : "up");
}

static void input_mouse(void* context, int dx, int dy, int wheel,
						unsigned buttons) {
	machine_mouse(context, dx, dy, wheel, (int)buttons);
	printf("Input mouse: %d,%d,%d,%u\n", dx, dy, wheel, buttons);
}

void actions_start(Actions* actions) {
	const InputSink sink = {
		.key = input_key, .mouse = input_mouse, .context = actions->machine};
	input_keyboard_start(&actions->keyboard, sink);
	input_mouse_start(&actions->mouse, sink,
					  actions->options->mouse_layout.bits
						  ? &actions->options->mouse_layout
						  : &input_boot_mouse);
}

static int change_cdrom(Machine* machine, const char* value) {
	const char* image = strcmp(value, "-") == 0 ? NULL : value;
	if (machine_cdrom(machine, image) != 0) {
		fprintf(stderr, "Cannot insert CD-ROM: %s\n", value);
		return 2;
	}
	return 0;
}

static void cdrom_sector(void* context, int start, int sectors, int sector) {
	Actions* actions = context;
	const Action* action = actions->in_read;
	if (start != action->read[0] || sectors != action->read[1] ||
		sector != action->read[2]) {
		return;
	}
	ide_watch_cd_read(machine_pc(actions->machine)->ide2, 0, NULL, NULL);
	actions->in_read = NULL;
	actions->failed = change_cdrom(actions->machine, action->value);
	if (!actions->failed) {
		printf(
			"CD changed during a read: %s, the drive holds sector %d of "
			"the READ of %d sectors from sector %d\n",
			action->value, sector, sectors, start);
		fflush(stdout);
	}
}

int actions_input(Actions* actions, uint64_t elapsed) {
	input_keyboard_repeat(&actions->keyboard, elapsed);
	input_mouse_poll(&actions->mouse, elapsed);
	const unsigned leds = machine_leds(actions->machine);
	if (leds != actions->leds) {
		actions->leds = leds;
		printf("Keyboard LEDs: PS/2 %u, USB output report %02X (%.6f Guest "
			   "seconds)\n",
			   leds, input_keyboard_leds(leds), (double)elapsed / 1000000.0);
	}
	while (actions->hid && elapsed >= actions->action_key_at) {
		uint8_t report[HID_REPORT_MAX];
		size_t length = 0;
		unsigned long count = 0;
		const char* next = hid_token(actions->hid_next, report, &length, &count);
		if (actions->hid_left == 0) {
			actions->hid_left = count;
		}
		if (actions->hid->kind == ACTION_HID_KEYBOARD) {
			input_keyboard_report(&actions->keyboard, report, length, elapsed);
		} else {
			input_mouse_report(&actions->mouse, report, length, elapsed);
		}
		actions->action_key_at += actions->hid->every_us;
		if (--actions->hid_left == 0) {
			actions->hid_next = next;
		}
		if (actions->hid_left == 0 && *next == '\0') {
			actions->hid = NULL;
			actions->action_index++;
			actions->action_key_at = 0;
		}
	}
	return actions->failed;
}

static int usage(const char* program) {
	fprintf(
		stderr,
		"Usage: %s --bios FILE --vga-bios FILE [--floppy FILE] [--disk FILE]\n"
		"       {--expect TEXT | --expect-line TEXT} --timeout GUEST_SECONDS "
		"--screenshot FILE\n"
		"       [--key-after TEXT --scan-codes NUMBER,NUMBER,...]\n"
		"       [--cdrom FILE] [--absent TEXT]\n"
		"       [--keyboard us|de]\n"
		"       [--wav FILE] [--sound-trace FILE]\n"
		"       [--boot disk|floppy] [--fpu on|off] [--on-stop end|reset]\n"
		"       [--sound none|adlib|sbpro|sb16] [--unsupported-sound COUNT]\n"
		"       [--on-shutdown reset|end]\n"
		"       [--speed default|16mhz|33mhz|40mhz] [--slice-us MICROSECONDS]\n"
		"       [--mouse DX,DY,DZ,BUTTONS after an action trigger]\n"
		"       [--hid-keyboard|--hid-mouse HEX[*COUNT],... after an action "
		"trigger [--every-ms MILLISECONDS]]\n"
		"       [--hid-mouse-descriptor HEX]\n"
		"       [--run-for GUEST_SECONDS] [--dump-memory FILE]\n"
		"       [--after-pixel X,Y,RRGGBB --key-events CODES]\n"
		"       [--after-tone PIT_DIVISOR | --after-dma CHANNEL,BYTES]\n"
		"       [--at-ms MILLISECONDS {--capture FILE | --key-events "
		"CODES}]...\n"
		"       [--after TEXT {--type TEXT | --change-cdrom FILE | "
		"--change-cdrom-in-read FILE --read START,COUNT,SECTOR | "
		"--change-floppy FILE|- | --capture FILE} [--delay-ms "
		"MILLISECONDS]]...\n",
		program);
	return 2;
}

int options_parse(Options* options, int argc, char** argv) {
	*options = (Options){.machine.hardware = {.mem_size = 16 * 1024 * 1024,
										.vga_mem_size = 2 * 1024 * 1024,
										.width = WIDTH,
										.height = HEIGHT,
										.cpu_gen = 3,
										.fill_cmos = 1},
						 .timeout = 60};
	for (int i = 1; i < argc; i += 2) {
		if (i + 1 == argc) {
			return usage(argv[0]);
		}
		const char* value = argv[i + 1];
		if (strcmp(argv[i], "--bios") == 0) {
			options->machine.hardware.bios = value;
		} else if (strcmp(argv[i], "--vga-bios") == 0) {
			options->machine.hardware.vga_bios = value;
		} else if (strcmp(argv[i], "--floppy") == 0) {
			options->machine.hardware.floppy = value;
		} else if (strcmp(argv[i], "--wav") == 0) {
			options->wav = value;
		} else if (strcmp(argv[i], "--sound-trace") == 0) {
			options->sound_trace = value;
		} else if (strcmp(argv[i], "--disk") == 0) {
			options->machine.boot.disk = value;
		} else if (strcmp(argv[i], "--boot") == 0) {
			if (strcmp(value, "disk") != 0 && strcmp(value, "floppy") != 0) {
				return usage(argv[0]);
			}
			options->machine.boot_order =
				strcmp(value, "disk") == 0 ? 0x12 : 0x21;
		} else if (strcmp(argv[i], "--fpu") == 0) {
			if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) {
				return usage(argv[0]);
			}
			options->machine.boot.fpu = strcmp(value, "on") == 0;
		} else if (strcmp(argv[i], "--sound") == 0) {
			if (strcmp(value, "none") == 0) {
				options->machine.hardware.sound = SOUND_NONE;
			} else if (strcmp(value, "adlib") == 0) {
				options->machine.hardware.sound = SOUND_ADLIB;
			} else if (strcmp(value, "sbpro") == 0) {
				options->machine.hardware.sound = SOUND_SBPRO;
			} else if (strcmp(value, "sb16") == 0) {
				options->machine.hardware.sound = SOUND_SB16;
			} else {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--unsupported-sound") == 0) {
			char* end = NULL;
			errno = 0;
			options->unsupported_sound = strtoul(value, &end, 10);
			if (errno || *end || end == value) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--speed") == 0) {
			options->machine.boot.clock = machine_speed(value);
			if (!options->machine.boot.clock) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--slice-us") == 0) {
			char* end = NULL;
			errno = 0;
			unsigned long slice = strtoul(value, &end, 10);
			if (errno || *end || end == value || slice < 1 || slice > 100000) {
				return usage(argv[0]);
			}
			options->machine.slice_us = (uint32_t)slice;
		} else if (strcmp(argv[i], "--on-stop") == 0) {
			if (strcmp(value, "reset") != 0 && strcmp(value, "end") != 0) {
				return usage(argv[0]);
			}
			options->reset_on_stop = strcmp(value, "reset") == 0;
		} else if (strcmp(argv[i], "--on-shutdown") == 0) {
			if (strcmp(value, "reset") != 0 && strcmp(value, "end") != 0) {
				return usage(argv[0]);
			}
			options->end_on_shutdown = strcmp(value, "end") == 0;
		} else if (strcmp(argv[i], "--cdrom") == 0) {
			options->machine.hardware.cdrom = value;
		} else if (strcmp(argv[i], "--absent") == 0) {
			options->absent = value;
		} else if (strcmp(argv[i], "--keyboard") == 0) {
			if (strcmp(value, "us") != 0 && strcmp(value, "de") != 0) {
				return usage(argv[0]);
			}
			options->german = strcmp(value, "de") == 0;
		} else if (strcmp(argv[i], "--dump-memory") == 0) {
			options->dump_memory = value;
		} else if (strcmp(argv[i], "--at-ms") == 0) {
			char* end = NULL;
			errno = 0;
			unsigned long time_ms = strtoul(value, &end, 10);
			if (errno || *end || end == value || time_ms > 3600000 ||
				options->action_count == MAX_ACTIONS ||
				(options->action_count &&
				 options->actions[options->action_count - 1].kind ==
					 ACTION_NONE)) {
				return usage(argv[0]);
			}
			options->actions[options->action_count].delay_us = 100000;
			options->actions[options->action_count++].at_us = time_ms * 1000;
		} else if (strcmp(argv[i], "--mouse") == 0) {
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_NONE) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count - 1];
			for (int field = 0; field < 4; field++) {
				char* end = NULL;
				errno = 0;
				long n = strtol(value, &end, 10);
				if (errno || end == value || n < -32767 || n > 32767 ||
					(field == 3 ? (*end || n < 0 || n > 7) : *end != ',')) {
					return usage(argv[0]);
				}
				action->mouse[field] = (int)n;
				value = end + (field != 3);
			}
			action->kind = ACTION_MOUSE;
		} else if (strcmp(argv[i], "--hid-keyboard") == 0 ||
				   strcmp(argv[i], "--hid-mouse") == 0) {
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_NONE ||
				!hid_valid(value)) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count - 1];
			action->value = value;
			action->every_us = 50000;
			action->kind = strcmp(argv[i], "--hid-keyboard") == 0
							   ? ACTION_HID_KEYBOARD
							   : ACTION_HID_MOUSE;
		} else if (strcmp(argv[i], "--every-ms") == 0) {
			char* end = NULL;
			errno = 0;
			unsigned long every = strtoul(value, &end, 10);
			if (!options->action_count ||
				(options->actions[options->action_count - 1].kind !=
					 ACTION_HID_KEYBOARD &&
				 options->actions[options->action_count - 1].kind !=
					 ACTION_HID_MOUSE) ||
				errno || end == value || *end || every < 1 || every > 60000) {
				return usage(argv[0]);
			}
			options->actions[options->action_count - 1].every_us = every * 1000;
		} else if (strcmp(argv[i], "--hid-mouse-descriptor") == 0) {
			uint8_t descriptor[HID_DESCRIPTOR_MAX];
			const size_t length = hex_bytes(value, value + strlen(value),
											descriptor, sizeof(descriptor));
			if (length == 0 ||
				!input_mouse_layout(&options->mouse_layout, descriptor,
									length)) {
				fprintf(stderr, "Refused HID mouse report descriptor\n");
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--key-events") == 0) {
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_NONE) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count - 1];
			action->kind = ACTION_TYPE;
			do {
				char* end = NULL;
				errno = 0;
				long code = strtol(value, &end, 10);
				if (errno || !advance_code(&value, end) || !code ||
					code < -127 || code > 127 ||
					action->event_count == MAX_EVENTS) {
					return usage(argv[0]);
				}
				action->events[action->event_count++] = (int)code;
			} while (*value);
		} else if (strcmp(argv[i], "--after-pixel") == 0 ||
				   strcmp(argv[i], "--after-tone") == 0 ||
				   strcmp(argv[i], "--after-dma") == 0 ||
				   strcmp(argv[i], "--after") == 0 ||
				   strcmp(argv[i], "--after-line") == 0) {
			if (options->action_count == MAX_ACTIONS || !*value ||
				(options->action_count &&
				 options->actions[options->action_count - 1].kind ==
					 ACTION_NONE)) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count++];
			action->delay_us = 100000;
			if (strcmp(argv[i], "--after-pixel") == 0) {
				unsigned x, y, colour;
				char extra;
				if (sscanf(value, "%4u,%4u,%6x%c", &x, &y, &colour,
						   &extra) != 3 || x >= WIDTH || y >= HEIGHT) {
					return usage(argv[0]);
				}
				action->pixel = y * WIDTH + x + 1;
				action->colour = framebuffer_rgb565(colour);
			} else if (strcmp(argv[i], "--after-tone") == 0) {
				char extra;
				if (sscanf(value, "%6d%c", &action->tone_divisor, &extra) != 1 ||
					action->tone_divisor < 1 || action->tone_divisor > 65536) {
					return usage(argv[0]);
				}
			} else if (strcmp(argv[i], "--after-dma") == 0) {
				char extra;
				if (sscanf(value, "%1u,%6u%c", &action->dma_channel,
						   &action->dma_bytes, &extra) != 2 ||
					action->dma_channel > 7 || action->dma_channel == 4 ||
					!action->dma_bytes ||
					action->dma_bytes > (65536u << (action->dma_channel >> 2)) ||
					(action->dma_channel > 4 && (action->dma_bytes & 1))) {
					return usage(argv[0]);
				}
			} else {
				action->exact = strcmp(argv[i], "--after-line") == 0;
				action->after = value;
			}
		} else if (strcmp(argv[i], "--delay-ms") == 0) {
			char* end = NULL;
			errno = 0;
			unsigned long delay = strtoul(value, &end, 10);
			const ActionKind kind =
				options->action_count
					? options->actions[options->action_count - 1].kind
					: ACTION_NONE;
			if ((kind != ACTION_TYPE && kind != ACTION_HID_KEYBOARD &&
				 kind != ACTION_HID_MOUSE) ||
				errno || end == value || *end || delay > 60000) {
				return usage(argv[0]);
			}
			options->actions[options->action_count - 1].delay_us = delay * 1000;
		} else if (strcmp(argv[i], "--read") == 0) {
			Action* action = options->action_count
								 ? &options->actions[options->action_count - 1]
								 : NULL;
			char extra;
			if (!action || action->kind != ACTION_CD_IN_READ ||
				sscanf(value, "%9d,%9d,%9d%c", &action->read[0],
					   &action->read[1], &action->read[2], &extra) != 3 ||
				action->read[0] < 0 || action->read[1] < 1 ||
				action->read[2] < action->read[0] ||
				action->read[2] - action->read[0] >= action->read[1]) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--type") == 0 ||
				   strcmp(argv[i], "--change-cdrom") == 0 ||
				   strcmp(argv[i], "--change-cdrom-in-read") == 0 ||
				   strcmp(argv[i], "--change-floppy") == 0 ||
				   strcmp(argv[i], "--capture") == 0) {
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_NONE) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count - 1];
			action->value = value;
			action->kind =
				strcmp(argv[i], "--type") == 0            ? ACTION_TYPE
				: strcmp(argv[i], "--capture") == 0       ? ACTION_CAPTURE
				: strcmp(argv[i], "--change-floppy") == 0 ? ACTION_FLOPPY
				: strcmp(argv[i], "--change-cdrom") == 0  ? ACTION_CD
														  : ACTION_CD_IN_READ;
			if (action->kind == ACTION_TYPE &&
				!encode_type(action, options->german)) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--expect") == 0 ||
				   strcmp(argv[i], "--expect-line") == 0) {
			options->expect = value;
			options->expect_line = strcmp(argv[i], "--expect-line") == 0;
		} else if (strcmp(argv[i], "--screenshot") == 0) {
			options->screenshot = value;
		} else if (strcmp(argv[i], "--key-after") == 0) {
			options->key_after = value;
		} else if (strcmp(argv[i], "--scan-codes") == 0) {
			const size_t capacity =
				sizeof(options->scan_codes) / sizeof(options->scan_codes[0]);
			do {
				char* end = NULL;
				errno = 0;
				unsigned long code = strtoul(value, &end, 0);
				if (errno || !advance_code(&value, end) || code < 1 ||
					code > 127 || options->key_count == capacity) {
					return usage(argv[0]);
				}
				options->scan_codes[options->key_count++] = (int)code;
			} while (*value);
		} else if (strcmp(argv[i], "--timeout") == 0 ||
				   strcmp(argv[i], "--run-for") == 0) {
			options->run_for = strcmp(argv[i], "--run-for") == 0;
			char* end = NULL;
			errno = 0;
			options->timeout = strtoul(value, &end, 10);
			if (errno != 0 || *end != '\0' || options->timeout < 1 ||
				options->timeout > 3600) {
				return usage(argv[0]);
			}
		} else {
			return usage(argv[0]);
		}
	}
	if (!options->machine.hardware.bios || !options->machine.hardware.vga_bios ||
		(!options->run_for && (!options->expect || !*options->expect)) ||
		!options->screenshot ||
		(options->key_after != NULL) != (options->key_count != 0) ||
		(options->sound_trace && !options->wav)) {
		return usage(argv[0]);
	}
	for (size_t index = 0; index < options->action_count; index++) {
		if (options->actions[index].kind == ACTION_NONE ||
			((options->actions[index].kind == ACTION_CD ||
			  options->actions[index].kind == ACTION_CD_IN_READ) &&
			 !options->machine.hardware.cdrom) ||
			(options->actions[index].kind == ACTION_CD_IN_READ &&
			 !options->actions[index].read[1])) {
			return usage(argv[0]);
		}
	}
	return 0;
}

int actions_run(Actions* actions, uint64_t elapsed) {
	if (actions->options->key_after && !actions->keys_started &&
		text_contains(actions->screen, actions->options->key_after)) {
		actions->keys_started = 1;
		actions->next_key_at = elapsed + 100000;
	}
	if (actions->keys_started &&
		actions->key_event < actions->options->key_count * 2 &&
		elapsed >= actions->next_key_at) {
		machine_key(actions->machine, actions->key_event % 2 == 0,
					actions->options->scan_codes[actions->key_event / 2]);
		actions->key_event++;
		actions->next_key_at = elapsed + 50000;
	}
	if (actions->action_index < actions->options->action_count) {
		const Action* action =
			&actions->options->actions[actions->action_index];
		if (!actions->action_key_at && action->pixel &&
			actions->pixels[action->pixel - 1] != action->colour) {
			return 0;
		}
		if (!actions->action_key_at && action->tone_divisor) {
			PC* pc = machine_pc(actions->machine);
			if (!pcspk_get_active_out(pc->pcspk) ||
				pit_get_mode(pc->pit, 2) != 3 ||
				pit_get_initial_count(pc->pit, 2) != action->tone_divisor) {
				return 0;
			}
		}
		if (!actions->action_key_at && action->dma_bytes) {
			PC* pc = machine_pc(actions->machine);
			unsigned high = action->dma_channel >> 2;
			unsigned channel = action->dma_channel & 3;
			I8257State* dma = high ? pc->isa_hdma : pc->isa_dma;
			if ((dma->mask & (1u << channel)) ||
				((dma->regs[channel].base[1] + 1u) << high) != action->dma_bytes) {
				return 0;
			}
		}
		if (actions->action_key_at ||
			(action->after
				 ? (action->exact
						? text_contains_line(actions->screen, action->after)
						: text_contains(actions->screen, action->after))
				 : elapsed >= action->at_us)) {
			if (action->kind == ACTION_HID_KEYBOARD ||
				action->kind == ACTION_HID_MOUSE) {
				if (!actions->hid) {
					actions->hid = action;
					actions->hid_next = action->value;
					actions->hid_left = 0;
					actions->action_key_at = elapsed + action->delay_us;
				}
			} else if (action->kind == ACTION_TYPE) {
				if (!actions->action_key_at) {
					actions->action_key_at = elapsed + action->delay_us;
				}
				if (elapsed >= actions->action_key_at) {
					int event = action->events[actions->action_event++];
					machine_key(actions->machine, event > 0,
								event > 0 ? event : -event);
					actions->action_key_at = elapsed + 50000;
					if (actions->action_event == action->event_count) {
						actions->action_index++;
						actions->action_event = 0;
						actions->action_key_at = 0;
					}
				}
			} else if (action->kind == ACTION_MOUSE) {
				machine_mouse(actions->machine, action->mouse[0],
							  action->mouse[1], action->mouse[2],
							  action->mouse[3]);
				printf("Mouse: %d,%d,%d,%d (%.6f Guest seconds)\n",
					   action->mouse[0], action->mouse[1], action->mouse[2],
					   action->mouse[3], (double)elapsed / 1000000.0);
				actions->action_index++;
			} else if (action->kind == ACTION_CD) {
				if (change_cdrom(actions->machine, action->value)) {
					return 2;
				}
				printf("CD changed: %s (%.6f Guest seconds)\n", action->value,
					   (double)elapsed / 1000000.0);
				fflush(stdout);
				actions->action_index++;
			} else if (action->kind == ACTION_CD_IN_READ) {
				if (ide_watch_cd_read(machine_pc(actions->machine)->ide2, 0,
									  cdrom_sector, actions)) {
					fprintf(stderr, "No CD-ROM drive to watch\n");
					return 2;
				}
				actions->in_read = action;
				actions->action_index++;
			} else if (action->kind == ACTION_FLOPPY) {
				const char* image =
					strcmp(action->value, "-") == 0 ? NULL : action->value;
				int result = machine_floppy(actions->machine, image, true);
				if (image && result != 0) {
					fprintf(stderr, "Cannot insert floppy: %s\n",
							action->value);
					return 2;
				}
				printf("Floppy changed: %s (%.6f Guest seconds)\n",
					   action->value, (double)elapsed / 1000000.0);
				actions->action_index++;
			} else {
				print_screen(actions->screen);
				print_frame(machine_pc(actions->machine), actions->pixels);
				if (save_screenshot(action->value, actions->pixels,
									actions->screen) != 0) {
					return 2;
				}
				actions->action_index++;
			}
		}
	}
	return 0;
}
