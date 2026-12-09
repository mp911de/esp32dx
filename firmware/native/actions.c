#include "actions.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "report.h"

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

static int usage(const char* program) {
	fprintf(
		stderr,
		"Usage: %s --bios FILE --vga-bios FILE [--floppy FILE] [--disk FILE]\n"
		"       {--expect TEXT | --expect-line TEXT} --timeout GUEST_SECONDS "
		"--screenshot FILE\n"
		"       [--key-after TEXT --scan-codes NUMBER,NUMBER,...]\n"
		"       [--cdrom FILE] [--absent TEXT]\n"
		"       [--keyboard us|de]\n"
		"       [--wav FILE] [--audio-frames 128|512] [--sound-trace FILE]\n"
		"       [--boot disk|floppy]\n"
		"       [--mouse DX,DY,DZ,BUTTONS after an action trigger]\n"
		"       [--run-for GUEST_SECONDS] [--dump-memory FILE]\n"
		"       [--at-ms MILLISECONDS {--capture FILE | --key-events "
		"CODES}]...\n"
		"       [--after TEXT {--type TEXT | --change-cdrom FILE | "
		"--change-floppy FILE|- | --capture "
		"FILE} [--delay-ms MILLISECONDS]]...\n",
		program);
	return 2;
}

int options_parse(Options* options, int argc, char** argv) {
	*options = (Options){.config = {.mem_size = 16 * 1024 * 1024,
									.vga_mem_size = 2 * 1024 * 1024,
									.width = WIDTH,
									.height = HEIGHT,
									.cpu_gen = 3,
									.fill_cmos = 1},
						 .timeout = 60,
						 .audio_frames = 128};
	for (int i = 1; i < argc; i += 2) {
		if (i + 1 == argc) {
			return usage(argv[0]);
		}
		const char* value = argv[i + 1];
		if (strcmp(argv[i], "--bios") == 0) {
			options->config.bios = value;
		} else if (strcmp(argv[i], "--vga-bios") == 0) {
			options->config.vga_bios = value;
		} else if (strcmp(argv[i], "--floppy") == 0) {
			options->config.fdd[0] = value;
		} else if (strcmp(argv[i], "--wav") == 0) {
			options->wav = value;
		} else if (strcmp(argv[i], "--sound-trace") == 0) {
			options->sound_trace = value;
		} else if (strcmp(argv[i], "--audio-frames") == 0) {
			if (strcmp(value, "128") != 0 && strcmp(value, "512") != 0) {
				return usage(argv[0]);
			}
			options->audio_frames = (unsigned int)strtoul(value, NULL, 10);
		} else if (strcmp(argv[i], "--disk") == 0) {
			options->config.disks[0] = value;
		} else if (strcmp(argv[i], "--boot") == 0) {
			if (strcmp(value, "disk") != 0 && strcmp(value, "floppy") != 0) {
				return usage(argv[0]);
			}
			options->boot_order = strcmp(value, "disk") == 0 ? 0x12 : 0x21;
		} else if (strcmp(argv[i], "--cdrom") == 0) {
			options->config.disks[2] = value;
			options->config.iscd[2] = 1;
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
				if (errno || end == value || (*end && *end != ',') || !code ||
					code < -127 || code > 127 ||
					action->event_count == MAX_EVENTS) {
					return usage(argv[0]);
				}
				action->events[action->event_count++] = (int)code;
				value = *end == ',' ? end + 1 : end;
				if (*end == ',' && !*value) {
					return usage(argv[0]);
				}
			} while (*value);
		} else if (strcmp(argv[i], "--after") == 0 ||
				   strcmp(argv[i], "--after-line") == 0) {
			if (options->action_count == MAX_ACTIONS || !*value ||
				(options->action_count &&
				 options->actions[options->action_count - 1].kind ==
					 ACTION_NONE)) {
				return usage(argv[0]);
			}
			options->actions[options->action_count].delay_us = 100000;
			options->actions[options->action_count].exact =
				strcmp(argv[i], "--after-line") == 0;
			options->actions[options->action_count++].after = value;
		} else if (strcmp(argv[i], "--delay-ms") == 0) {
			char* end = NULL;
			errno = 0;
			unsigned long delay = strtoul(value, &end, 10);
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_TYPE ||
				errno || end == value || *end || delay > 60000) {
				return usage(argv[0]);
			}
			options->actions[options->action_count - 1].delay_us = delay * 1000;
		} else if (strcmp(argv[i], "--type") == 0 ||
				   strcmp(argv[i], "--change-cdrom") == 0 ||
				   strcmp(argv[i], "--change-floppy") == 0 ||
				   strcmp(argv[i], "--capture") == 0) {
			if (!options->action_count ||
				options->actions[options->action_count - 1].kind !=
					ACTION_NONE) {
				return usage(argv[0]);
			}
			Action* action = &options->actions[options->action_count - 1];
			action->value = value;
			action->kind = strcmp(argv[i], "--type") == 0      ? ACTION_TYPE
						   : strcmp(argv[i], "--capture") == 0 ? ACTION_CAPTURE
						   : strcmp(argv[i], "--change-floppy") == 0
							   ? ACTION_FLOPPY
							   : ACTION_CD;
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
			do {
				char* end = NULL;
				errno = 0;
				unsigned long code = strtoul(value, &end, 0);
				if (errno != 0 || end == value ||
					(*end != '\0' && *end != ',') || code < 1 || code > 127 ||
					options->key_count == 32) {
					return usage(argv[0]);
				}
				options->scan_codes[options->key_count++] = (int)code;
				value = *end == ',' ? end + 1 : end;
				if (*end == ',' && !*value) {
					return usage(argv[0]);
				}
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
	if (!options->config.bios || !options->config.vga_bios ||
		(!options->run_for && (!options->expect || !*options->expect)) ||
		!options->screenshot ||
		(options->key_after != NULL) != (options->key_count != 0) ||
		(options->sound_trace && !options->wav)) {
		return usage(argv[0]);
	}
	for (size_t index = 0; index < options->action_count; index++) {
		if (options->actions[index].kind == ACTION_NONE ||
			(options->actions[index].kind == ACTION_CD &&
			 !options->config.disks[2])) {
			return usage(argv[0]);
		}
	}
	return 0;
}

int actions_run(Actions* actions, uint64_t elapsed) {
	if (actions->options->key_after && !actions->keys_started &&
		contains(actions->screen, actions->options->key_after)) {
		actions->keys_started = 1;
		actions->next_key_at = elapsed + 100000;
	}
	if (actions->keys_started &&
		actions->key_event < actions->options->key_count * 2 &&
		elapsed >= actions->next_key_at) {
		ps2_put_keycode(actions->pc->kbd, actions->key_event % 2 == 0,
						actions->options->scan_codes[actions->key_event / 2]);
		actions->key_event++;
		actions->next_key_at = elapsed + 50000;
	}
	if (actions->action_index < actions->options->action_count) {
		const Action* action =
			&actions->options->actions[actions->action_index];
		if (actions->action_key_at ||
			(action->after
				 ? (action->exact
						? contains_line(actions->screen, action->after)
						: contains(actions->screen, action->after))
				 : elapsed >= action->at_us)) {
			if (action->kind == ACTION_TYPE) {
				if (!actions->action_key_at) {
					actions->action_key_at = elapsed + action->delay_us;
				}
				if (elapsed >= actions->action_key_at) {
					int event = action->events[actions->action_event++];
					ps2_put_keycode(actions->pc->kbd, event > 0,
									event > 0 ? event : -event);
					actions->action_key_at = elapsed + 50000;
					if (actions->action_event == action->event_count) {
						actions->action_index++;
						actions->action_event = 0;
						actions->action_key_at = 0;
					}
				}
			} else if (action->kind == ACTION_MOUSE) {
				actions->mouse_buttons = action->mouse[3];
				ps2_mouse_event(actions->pc->mouse, action->mouse[0],
								action->mouse[1], action->mouse[2],
								action->mouse[3]);
				printf("Mouse: %d,%d,%d,%d (%.6f Guest seconds)\n",
					   action->mouse[0], action->mouse[1], action->mouse[2],
					   action->mouse[3], (double)elapsed / 1000000.0);
				actions->action_index++;
			} else if (action->kind == ACTION_CD) {
				ide_change_cd(actions->pc->ide2, 0, action->value);
				printf("CD changed: %s (%.6f Guest seconds)\n", action->value,
					   (double)elapsed / 1000000.0);
				fflush(stdout);
				actions->action_index++;
			} else if (action->kind == ACTION_FLOPPY) {
				const char* image =
					strcmp(action->value, "-") == 0 ? NULL : action->value;
				int result =
					emulink_attach_floppy(actions->pc->emulink, 0, image);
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
				print_frame(actions->pc, actions->pixels);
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
