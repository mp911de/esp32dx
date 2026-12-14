#include <SDL.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "machine-core.h"

enum { WIDTH = 720, HEIGHT = 480, MAX_MEDIA = 16, FRAME_US = 16667 };

typedef struct {
	const char* paths[MAX_MEDIA];
	int count;
	int current;
} Media;

static const int keys[SDL_NUM_SCANCODES] = {
	[SDL_SCANCODE_ESCAPE] = 1,
	[SDL_SCANCODE_1] = 2,
	[SDL_SCANCODE_2] = 3,
	[SDL_SCANCODE_3] = 4,
	[SDL_SCANCODE_4] = 5,
	[SDL_SCANCODE_5] = 6,
	[SDL_SCANCODE_6] = 7,
	[SDL_SCANCODE_7] = 8,
	[SDL_SCANCODE_8] = 9,
	[SDL_SCANCODE_9] = 10,
	[SDL_SCANCODE_0] = 11,
	[SDL_SCANCODE_MINUS] = 12,
	[SDL_SCANCODE_EQUALS] = 13,
	[SDL_SCANCODE_BACKSPACE] = 14,
	[SDL_SCANCODE_TAB] = 15,
	[SDL_SCANCODE_Q] = 16,
	[SDL_SCANCODE_W] = 17,
	[SDL_SCANCODE_E] = 18,
	[SDL_SCANCODE_R] = 19,
	[SDL_SCANCODE_T] = 20,
	[SDL_SCANCODE_Y] = 21,
	[SDL_SCANCODE_U] = 22,
	[SDL_SCANCODE_I] = 23,
	[SDL_SCANCODE_O] = 24,
	[SDL_SCANCODE_P] = 25,
	[SDL_SCANCODE_LEFTBRACKET] = 26,
	[SDL_SCANCODE_RIGHTBRACKET] = 27,
	[SDL_SCANCODE_RETURN] = 28,
	[SDL_SCANCODE_LCTRL] = 29,
	[SDL_SCANCODE_A] = 30,
	[SDL_SCANCODE_S] = 31,
	[SDL_SCANCODE_D] = 32,
	[SDL_SCANCODE_F] = 33,
	[SDL_SCANCODE_G] = 34,
	[SDL_SCANCODE_H] = 35,
	[SDL_SCANCODE_J] = 36,
	[SDL_SCANCODE_K] = 37,
	[SDL_SCANCODE_L] = 38,
	[SDL_SCANCODE_SEMICOLON] = 39,
	[SDL_SCANCODE_APOSTROPHE] = 40,
	[SDL_SCANCODE_GRAVE] = 41,
	[SDL_SCANCODE_LSHIFT] = 42,
	[SDL_SCANCODE_BACKSLASH] = 43,
	[SDL_SCANCODE_NONUSHASH] = 43,
	[SDL_SCANCODE_Z] = 44,
	[SDL_SCANCODE_X] = 45,
	[SDL_SCANCODE_C] = 46,
	[SDL_SCANCODE_V] = 47,
	[SDL_SCANCODE_B] = 48,
	[SDL_SCANCODE_N] = 49,
	[SDL_SCANCODE_M] = 50,
	[SDL_SCANCODE_COMMA] = 51,
	[SDL_SCANCODE_PERIOD] = 52,
	[SDL_SCANCODE_SLASH] = 53,
	[SDL_SCANCODE_RSHIFT] = 54,
	[SDL_SCANCODE_KP_MULTIPLY] = 55,
	[SDL_SCANCODE_LALT] = 56,
	[SDL_SCANCODE_SPACE] = 57,
	[SDL_SCANCODE_CAPSLOCK] = 58,
	[SDL_SCANCODE_F1] = 59,
	[SDL_SCANCODE_F2] = 60,
	[SDL_SCANCODE_F3] = 61,
	[SDL_SCANCODE_F4] = 62,
	[SDL_SCANCODE_F5] = 63,
	[SDL_SCANCODE_F6] = 64,
	[SDL_SCANCODE_F7] = 65,
	[SDL_SCANCODE_F8] = 66,
	[SDL_SCANCODE_F9] = 67,
	[SDL_SCANCODE_F10] = 68,
	[SDL_SCANCODE_NUMLOCKCLEAR] = 69,
	[SDL_SCANCODE_SCROLLLOCK] = 70,
	[SDL_SCANCODE_KP_7] = 71,
	[SDL_SCANCODE_KP_8] = 72,
	[SDL_SCANCODE_KP_9] = 73,
	[SDL_SCANCODE_KP_MINUS] = 74,
	[SDL_SCANCODE_KP_4] = 75,
	[SDL_SCANCODE_KP_5] = 76,
	[SDL_SCANCODE_KP_6] = 77,
	[SDL_SCANCODE_KP_PLUS] = 78,
	[SDL_SCANCODE_KP_1] = 79,
	[SDL_SCANCODE_KP_2] = 80,
	[SDL_SCANCODE_KP_3] = 81,
	[SDL_SCANCODE_KP_0] = 82,
	[SDL_SCANCODE_KP_PERIOD] = 83,
	[SDL_SCANCODE_NONUSBACKSLASH] = 86,
	[SDL_SCANCODE_F11] = 87,
	[SDL_SCANCODE_F12] = 88,
	[SDL_SCANCODE_KP_ENTER] = 96,
	[SDL_SCANCODE_RCTRL] = 97,
	[SDL_SCANCODE_KP_DIVIDE] = 98,
	[SDL_SCANCODE_RALT] = 100,
	[SDL_SCANCODE_HOME] = 102,
	[SDL_SCANCODE_UP] = 103,
	[SDL_SCANCODE_PAGEUP] = 104,
	[SDL_SCANCODE_LEFT] = 105,
	[SDL_SCANCODE_RIGHT] = 106,
	[SDL_SCANCODE_END] = 107,
	[SDL_SCANCODE_DOWN] = 108,
	[SDL_SCANCODE_PAGEDOWN] = 109,
	[SDL_SCANCODE_INSERT] = 110,
	[SDL_SCANCODE_DELETE] = 111,
};

uint64_t machine_clock_us(void) {
	struct timespec now;
	clock_gettime(CLOCK_MONOTONIC, &now);
	return (uint64_t)now.tv_sec * 1000000 + (uint64_t)now.tv_nsec / 1000;
}

void machine_clock_wait(uint64_t due_us) {
	uint64_t now = machine_clock_us();
	if (due_us > now) {
		struct timespec pause = {
			.tv_sec = (time_t)((due_us - now) / 1000000),
			.tv_nsec = (long)((due_us - now) % 1000000) * 1000};
		nanosleep(&pause, NULL);
	}
}

uint32_t get_uticks(void) { return (uint32_t)machine_clock_us(); }

time_t native_time(time_t* result) { return time(result); }

int native_clock_gettime(clockid_t clock_id, struct timespec* result) {
	return clock_gettime(clock_id, result);
}

static void redraw(void* dirty, int x, int y, int width, int height) {
	(void)x;
	(void)y;
	(void)width;
	(void)height;
	*(int*)dirty = 1;
}

static const char* name_of(const Media* media) {
	if (media->count == 0) {
		return "none";
	}
	const char* path = media->paths[media->current];
	const char* slash = strrchr(path, '/');
	return slash != NULL ? slash + 1 : path;
}

static void show_title(SDL_Window* window, const Media* floppies,
					   const Media* discs, int grabbed) {
	char title[512];
	snprintf(title, sizeof(title), "esp386dx  A: %s  CD: %s  %s",
			 name_of(floppies), name_of(discs),
			 grabbed ? "Cmd+G releases the mouse" : "Cmd+G captures the mouse");
	SDL_SetWindowTitle(window, title);
}

static int add_media(Media* media, const char* path) {
	if (media->count == MAX_MEDIA) {
		return 0;
	}
	media->paths[media->count++] = path;
	return 1;
}

static const char* next_media(Media* media) {
	if (media->count < 2) {
		return NULL;
	}
	media->current = (media->current + 1) % media->count;
	return media->paths[media->current];
}

static int usage(const char* program) {
	fprintf(
		stderr,
		"Usage: %s [--floppy FILE]... [--disk FILE] [--cdrom FILE]...\n"
		"          [--bios FILE] [--vga-bios FILE] [--fpu on|off]\n"
		"          [--speed default|16mhz|33mhz|40mhz]\n"
		"\n"
		"Runs the Guest in a window with the wall clock, keyboard, mouse and "
		"sound.\n"
		"It uses the core and the BIOS of the native build. Images are opened "
		"for\n"
		"writing, so pass copies. The first --floppy is drive A:, the first "
		"--cdrom\n"
		"the CD drive. Keys follow their position, so set the layout in the "
		"Guest.\n"
		"\n"
		"  Cmd+F   insert the next --floppy image into A:\n"
		"  Cmd+D   insert the next --cdrom image\n"
		"  Cmd+G   capture or release the mouse\n"
		"  Cmd+Q   quit\n"
		"\n"
		"Build and start MS-DOS 6.22 Setup with an empty 64 MiB hard disk:\n"
		"  cmake --workflow --preset window\n"
		"  cp ../software/msdos-6.22-de/Disk0[123].img build/\n"
		"  mkfile -n 64m build/dos.img\n"
		"  build/native/esp386dx-window --floppy build/Disk01.img --floppy "
		"build/Disk02.img \\\n"
		"      --floppy build/Disk03.img --disk build/dos.img\n",
		program);
	return 2;
}

static int buttons(uint32_t state) {
	return !!(state & SDL_BUTTON_LMASK) | !!(state & SDL_BUTTON_RMASK) << 1 |
		   !!(state & SDL_BUTTON_MMASK) << 2;
}

static void mix(void* machine, Uint8* stream, int length) {
	machine_sound(machine, (int16_t*)stream, (unsigned int)length / 4);
}

static void release_keys(Machine* machine, unsigned char* pressed) {
	for (int scancode = 0; scancode < SDL_NUM_SCANCODES; scancode++) {
		if (pressed[scancode]) {
			machine_key(machine, 0, keys[scancode]);
			pressed[scancode] = 0;
		}
	}
}

int main(int argc, char** argv) {
	static char bios[PATH_MAX];
	static char vga_bios[PATH_MAX];
	char* base = SDL_GetBasePath();
	snprintf(bios, sizeof(bios), "%sbios.bin", base != NULL ? base : "");
	snprintf(vga_bios, sizeof(vga_bios), "%svgabios.bin",
			 base != NULL ? base : "");
	SDL_free(base);
	MachineConfig machine_config = {.hardware = {.mem_size = 16 * 1024 * 1024,
										   .vga_mem_size = 2 * 1024 * 1024,
										   .width = WIDTH,
										   .height = HEIGHT,
										   .cpu_gen = 3,
										   .fill_cmos = 1,
										   .bios = bios,
										   .vga_bios = vga_bios}};
	Media floppies = {0};
	Media discs = {0};
	for (int i = 1; i < argc; i += 2) {
		const char* value = i + 1 < argc ? argv[i + 1] : NULL;
		if (value == NULL) {
			return usage(argv[0]);
		} else if (strcmp(argv[i], "--floppy") == 0) {
			if (!add_media(&floppies, value)) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--cdrom") == 0) {
			if (!add_media(&discs, value)) {
				return usage(argv[0]);
			}
		} else if (strcmp(argv[i], "--disk") == 0) {
			machine_config.boot.disk = value;
		} else if (strcmp(argv[i], "--bios") == 0) {
			machine_config.hardware.bios = value;
		} else if (strcmp(argv[i], "--vga-bios") == 0) {
			machine_config.hardware.vga_bios = value;
		} else if (strcmp(argv[i], "--fpu") == 0) {
			if (strcmp(value, "on") != 0 && strcmp(value, "off") != 0) {
				return usage(argv[0]);
			}
			machine_config.boot.fpu = strcmp(value, "on") == 0;
		} else if (strcmp(argv[i], "--speed") == 0) {
			machine_config.boot.clock = machine_speed(value);
			if (!machine_config.boot.clock) {
				return usage(argv[0]);
			}
		} else {
			return usage(argv[0]);
		}
	}
	if (floppies.count == 0 && machine_config.boot.disk == NULL &&
		discs.count == 0) {
		return usage(argv[0]);
	}
	machine_config.hardware.floppy = floppies.count ? floppies.paths[0] : NULL;
	if (discs.count) {
		machine_config.hardware.cdrom = discs.paths[0];
	}

	SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "nearest");
	if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
		fprintf(stderr, "SDL: %s\n", SDL_GetError());
		return 2;
	}
	SDL_Window* window = SDL_CreateWindow(
		"esp386dx", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, WIDTH,
		HEIGHT, SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE);
	SDL_Renderer* renderer =
		window != NULL ? SDL_CreateRenderer(window, -1, 0) : NULL;
	SDL_Texture* texture =
		renderer != NULL
			? SDL_CreateTexture(renderer, SDL_PIXELFORMAT_RGB888,
								SDL_TEXTUREACCESS_STREAMING, WIDTH, HEIGHT)
			: NULL;
	if (texture == NULL ||
		SDL_RenderSetLogicalSize(renderer, WIDTH, HEIGHT) != 0 ||
		SDL_RenderSetIntegerScale(renderer, SDL_TRUE) != 0) {
		fprintf(stderr, "SDL: %s\n", SDL_GetError());
		return 2;
	}

	uint32_t* pixels = bigmalloc(WIDTH * HEIGHT * sizeof(*pixels));
	int dirty = 1;
	Machine* machine = machine_new(&machine_config, redraw, &dirty, pixels);
	if (machine == NULL) {
		return 2;
	}

	SDL_AudioSpec wanted = {.freq = 44100,
							.format = AUDIO_S16SYS,
							.channels = 2,
							.samples = 128,
							.callback = mix,
							.userdata = machine};
	SDL_AudioSpec obtained;
	SDL_AudioDeviceID audio =
		SDL_OpenAudioDevice(NULL, 0, &wanted, &obtained, 0);
	if (audio == 0) {
		fprintf(stderr, "No sound: %s\n", SDL_GetError());
	} else {
		fprintf(stderr, "Sound: %s, %d Hz, %d channels, %d samples\n",
				SDL_GetCurrentAudioDriver(), obtained.freq, obtained.channels,
				obtained.samples);
		SDL_PauseAudioDevice(audio, 0);
	}

	int grabbed = 0;
	unsigned char pressed[SDL_NUM_SCANCODES] = {0};
	show_title(window, &floppies, &discs, grabbed);
	uint32_t next_frame = get_uticks();
	int running = 1;
	MachineState state = MACHINE_RUNNING;
	while (running && state != MACHINE_OFF) {
		state = machine_step(machine);
		machine_draw(machine);
		if (state == MACHINE_STOPPED) {
			const MachineStop* stop = machine_stop(machine);
			fprintf(stderr, "Guest stopped: %s at %04X:%08X, resetting\n",
					stop->reason, stop->cs, stop->ip);
			machine_reset(machine);
		}
		if ((int32_t)(get_uticks() - next_frame) < 0) {
			continue;
		}
		next_frame = get_uticks() + FRAME_US;
		SDL_Event event;
		while (SDL_PollEvent(&event)) {
			switch (event.type) {
				case SDL_QUIT:
					running = 0;
					break;
				case SDL_WINDOWEVENT:
					if (event.window.event == SDL_WINDOWEVENT_FOCUS_LOST) {
						release_keys(machine, pressed);
					}
					break;
				case SDL_KEYDOWN:
				case SDL_KEYUP: {
					SDL_Scancode scancode = event.key.keysym.scancode;
					int down = event.type == SDL_KEYDOWN;
					if (down && (event.key.keysym.mod & KMOD_GUI)) {
						const char* path = NULL;
						if (scancode == SDL_SCANCODE_F &&
							(path = next_media(&floppies)) != NULL) {
							machine_floppy(machine, path, true);
						} else if (scancode == SDL_SCANCODE_D &&
								   (path = next_media(&discs)) != NULL) {
							machine_cdrom(machine, path);
						} else if (scancode == SDL_SCANCODE_Q) {
							running = 0;
						} else if (scancode == SDL_SCANCODE_G) {
							grabbed = !grabbed;
							SDL_SetRelativeMouseMode(grabbed ? SDL_TRUE
															 : SDL_FALSE);
						}
						show_title(window, &floppies, &discs, grabbed);
					} else if (keys[scancode] && (down || pressed[scancode])) {
						pressed[scancode] = (unsigned char)down;
						machine_key(machine, down, keys[scancode]);
					}
					break;
				}
				case SDL_MOUSEMOTION:
					if (grabbed) {
						machine_mouse(machine, event.motion.xrel,
									  event.motion.yrel, 0,
									  buttons(event.motion.state));
					}
					break;
				case SDL_MOUSEBUTTONDOWN:
				case SDL_MOUSEBUTTONUP:
				case SDL_MOUSEWHEEL:
					if (grabbed) {
						machine_mouse(
							machine, 0, 0,
							event.type == SDL_MOUSEWHEEL ? -event.wheel.y : 0,
							buttons(SDL_GetMouseState(NULL, NULL)));
					}
					break;
				default:
					break;
			}
		}
		if (dirty) {
			dirty = 0;
			SDL_UpdateTexture(texture, NULL, pixels,
							  WIDTH * (int)sizeof(*pixels));
			SDL_RenderClear(renderer);
			SDL_RenderCopy(renderer, texture, NULL, NULL);
			SDL_RenderPresent(renderer);
		}
	}
	SDL_Quit();
	fprintf(stderr, "Sound shortfall: %llu frames\n",
			(unsigned long long)machine_missing_audio_frames(machine));
	return 0;
}
