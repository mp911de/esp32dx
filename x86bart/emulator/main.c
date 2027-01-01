#include <ctype.h>
#include <stdarg.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#include "cp437.h"
#include "machine-internal.h"
#include "mt32.h"
#include "pcm.h"
#include "text-screen.h"
#include "vga-text.h"

enum { RAM = 16 << 20, VRAM = 1 << 20, PAGE = 16384 };
enum { SCREEN_WIDTH = 1920, SCREEN_HEIGHT = 1200 };
enum { INSTALL, INTERPRET, RUN, CHECK };

static const char* const modes[] = {"install", "interpret", "run", "check"};
static uint8_t* arena;
static uint16_t screen[SCREEN_WIDTH * SCREEN_HEIGHT];
static size_t arena_used;
static Machine* machine;
static bool stopped;
static char start_folder[1024];

uint64_t insns_native __attribute__((weak));
uint64_t insns_interp __attribute__((weak));
unsigned long long bart_rv_retired __attribute__((weak));
void bart_totals(unsigned long long* checked, unsigned long long* mismatches);
void bart_programs(void (*each)(const char* path, unsigned long long ran));

static uint8_t* low_memory(size_t size) {
	const uint32_t low = 0x20000000;
	uint8_t* room = mmap(NULL, 0x100000000 + size, PROT_NONE, MAP_PRIVATE | MAP_ANON, -1, 0);
	if (room == MAP_FAILED) {
		return NULL;
	}
	room += low - (uint32_t)(uintptr_t)room;
	return mprotect(room, size, PROT_READ | PROT_WRITE) == 0 ? room : NULL;
}

void* bigmalloc(size_t size) {
	const size_t start = arena_used;
	arena_used += (size + PAGE - 1) & ~(size_t)(PAGE - 1);
	if (arena_used > RAM + VRAM) {
		abort();
	}
	return arena + start;
}

int load_rom(void* memory, const char* file, uword addr, int backward) {
	FILE* rom = fopen(file, "rb");
	if (rom == NULL || fseek(rom, 0, SEEK_END) != 0) {
		perror(file);
		exit(2);
	}
	const long size = ftell(rom);
	rewind(rom);
	if (fread((uint8_t*)memory + addr - (backward ? size : 0), 1, (size_t)size,
			  rom) != (size_t)size) {
		exit(2);
	}
	fclose(rom);
	return (int)size;
}

static bool debugging;

static void say(const char* level, const char* logger, const char* format, ...) {
	if (!debugging && strcmp(level, "DEBUG") == 0) {
		return;
	}
	char stamp[32];
	const time_t now = (time)(NULL);
	strftime(stamp, sizeof(stamp), "%Y-%m-%d %H:%M:%S", localtime(&now));
	printf("[%s] [%s] [main] %s: ", stamp, level, logger);
	va_list arguments;
	va_start(arguments, format);
	vprintf(format, arguments);
	va_end(arguments);
	putchar('\n');
}

static void say_line(char* line, size_t* length, const char* level, const char* logger, const char* text) {
	for (; *text; text++) {
		if (*text != '\n' && *length < 255) {
			line[(*length)++] = *text;
			continue;
		}
		line[*length] = 0;
		*length = 0;
		const bool ours = strncmp(line, "BART ", 5) == 0;
		if (line[0] != 0) {
			say(level, ours ? "bart" : logger, "%s", line + (ours ? 5 : 0));
		}
	}
}

static int core_line(const char* format, va_list arguments) {
	static char line[256];
	static size_t length;
	char text[1024];
	const int count = vsnprintf(text, sizeof(text), format, arguments);
	say_line(line, &length, "INFO", "core", text);
	return count;
}

int core_say(const char* format, ...) {
	va_list arguments;
	va_start(arguments, format);
	const int count = core_line(format, arguments);
	va_end(arguments);
	return count;
}

int core_write(FILE* file, const char* format, ...) {
	va_list arguments;
	va_start(arguments, format);
	const int count = file == stderr ? core_line(format, arguments) : vfprintf(file, format, arguments);
	va_end(arguments);
	return count;
}

int bios_say(int c) {
	static char line[256];
	static size_t length;
	const char text[2] = {(char)c, 0};
	say_line(line, &length, "DEBUG", "bios", text);
	return c;
}

uint64_t machine_clock_us(void) {
	uint64_t us = 0;
	return machine_guest_us(&us) ? us : 0;
}
uint32_t get_uticks(void) { return (uint32_t)machine_clock_us(); }
void machine_clock_wait(uint64_t due) { (void)due; }
int skip_usleep(unsigned us) {
	(void)us;
	return 0;
}
time_t guest_time(time_t* out) {
	const time_t now = 788918400 + (time_t)(machine_clock_us() / 1000000);
	if (out) {
		*out = now;
	}
	return now;
}

typedef struct {
	uint8_t* data;
	long size, at;
} PrivateCopy;

static int volatile_read(void* cookie, char* out, int n) {
	PrivateCopy* v = cookie;
	if (n > v->size - v->at) {
		n = (int)(v->size - v->at);
	}
	memcpy(out, v->data + v->at, (size_t)n);
	v->at += n;
	return n;
}
static int volatile_write(void* cookie, const char* in, int n) {
	PrivateCopy* v = cookie;
	if (n > v->size - v->at) {
		return -1;
	}
	memcpy(v->data + v->at, in, (size_t)n);
	v->at += n;
	return n;
}
static fpos_t volatile_seek(void* cookie, fpos_t offset, int whence) {
	PrivateCopy* v = cookie;
	v->at = (long)(whence == SEEK_SET ? offset : whence == SEEK_CUR ? v->at + offset : v->size + offset);
	return v->at;
}

static const char* writable_disk;
FILE* open_discarding_writes(const char* path, const char* mode) {
	if (strcmp(mode, "r+b") != 0 || (writable_disk != NULL && strcmp(path, writable_disk) == 0)) {
		return fopen(path, mode);
	}
	FILE* file = fopen(path, "rb");
	if (file == NULL) {
		return NULL;
	}
	PrivateCopy* v = calloc(1, sizeof(*v));
	fseek(file, 0, SEEK_END);
	v->size = ftell(file);
	v->data = mmap(NULL, (size_t)v->size, PROT_READ | PROT_WRITE, MAP_PRIVATE,
				   fileno(file), 0);
	fclose(file);
	return v->data == MAP_FAILED ? NULL
								 : funopen(v, volatile_read, volatile_write,
										   volatile_seek, NULL);
}

void machine_disk_error(void* context, int writing) {
	(void)context;
	fprintf(stderr, "disk error writing=%d\n", writing);
	exit(2);
}
int machine_disk(Machine* m, const char* path) {
	(void)m;
	(void)path;
	return -1;
}
int machine_cdrom(Machine* m, const char* path) {
	(void)m;
	(void)path;
	return -1;
}
const char* cdrom_folder(const char* path) {
	(void)path;
	return NULL;
}
void exchange_disc_close(ExchangeDisc* disc) { (void)disc; }
void* storage_startup_checkpoint(void) { return NULL; }
void storage_startup_rollback(void* checkpoint) { (void)checkpoint; }

enum { DELAYED_STEP = 1000 };
extern bool fast_replays;
static FILE* step_ends;
static bool replaying;
static int delay;
static uint32_t steps, steps_apart;
static int64_t latest;

static uint32_t replay_step(CPUI386* cpu, uint32_t wanted) {
	const uint32_t from = *machine->cpu.timers.counter;
	uint32_t ran = 0, before;
	do {
		before = ran;
		cpui386_step(cpu, (int)(wanted - ran));
		ran = *machine->cpu.timers.counter - from;
	} while (ran < wanted && ran != before);
	return ran;
}

void emulator_step(CPUI386* cpu, int clocks) {
	steps++;
	uint32_t ran = 0;
	if (step_ends != NULL && replaying) {
		const bool known = fread(&ran, sizeof(ran), 1, step_ends) == 1;
		steps_apart += !known || replay_step(cpu, ran ? ran : (uint32_t)clocks) != ran;
		return;
	}
	const uint32_t from = *machine->cpu.timers.counter;
	cpui386_step(cpu, clocks + (steps == DELAYED_STEP ? delay : 0));
	ran = *machine->cpu.timers.counter - from;
	const int64_t late = (int64_t)(cpu_clock(&machine->cpu) - machine->cpu.step_end);
	if (ran != 0 && late > latest) {
		latest = late;
	}
	if (step_ends != NULL) {
		fwrite(&ran, sizeof(ran), 1, step_ends);
	}
}

static void ignore_redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static void picture_offered(void* context) { (void)context; }

static MachinePicture picture_shown(void) {
	FramebufferView view = {0};
	Framebuffer* framebuffer = machine_framebuffer(machine);
	if (framebuffer_read_begin(framebuffer, &view)) {
		framebuffer_read_end(framebuffer);
	}
	if (view.pixels == NULL) {
		return machine_picture(machine);
	}
	const size_t at = (size_t)(view.pixels - screen);
	return (MachinePicture){.x = (int)(at % SCREEN_WIDTH),
							.y = (int)(at / SCREEN_WIDTH),
							.width = (int)view.width,
							.height = (int)view.height,
							.stride = SCREEN_WIDTH};
}

enum { VIEW_RATE = 30, VIEW_WIDTH = 640, VIEW_HEIGHT = 480, EXACT_RATE = 1000000 / FRAMEBUFFER_INTERVAL_US };
static enum { NOT_RECORDING, RECORDING } recording;
static FILE* exact;
static FILE* view;
static FILE* sound;
static const char* filmed;
static const char* record_path;
static uint64_t film_began, exact_frames, view_frames;

static void drain_sound(FILE* out) {
	int16_t block[MACHINE_SOUND_FRAMES * 2];
	while (machine_claim_guest_audio_block(machine)) {
		machine_mix_audio(machine, block, MACHINE_SOUND_FRAMES);
		if (out != NULL) {
			fwrite(block, 4, MACHINE_SOUND_FRAMES, out);
		}
	}
}

static void film_row(FILE* out, const uint16_t* from, int width, int step) {
	uint8_t row[SCREEN_WIDTH * 3];
	for (int x = 0; x < width; x++) {
		const uint32_t colour = framebuffer_rgb888(from[x * step / width]);
		row[x * 3] = (uint8_t)(colour >> 16);
		row[x * 3 + 1] = (uint8_t)(colour >> 8);
		row[x * 3 + 2] = (uint8_t)colour;
	}
	fwrite(row, 3, (size_t)width, out);
}

static void film_step(void) {
	drain_sound(sound);
	const uint64_t passed = machine_clock_us() - film_began;
	for (; passed * EXACT_RATE >= exact_frames * 1000000; exact_frames++) {
		for (int y = 0; y < SCREEN_HEIGHT; y++) {
			film_row(exact, screen + (size_t)y * SCREEN_WIDTH, SCREEN_WIDTH, SCREEN_WIDTH);
		}
	}
	for (; passed * VIEW_RATE >= view_frames * 1000000; view_frames++) {
		const MachinePicture p = picture_shown();
		for (int y = 0; y < VIEW_HEIGHT; y++) {
			film_row(view, screen + (size_t)(p.y + y * p.height / VIEW_HEIGHT) * SCREEN_WIDTH + (size_t)p.x, VIEW_WIDTH, p.width);
		}
	}
}

static FILE* open_video_encoder(const char* path, int width, int height, int rate, const char* coding) {
	char command[4096];
	snprintf(command, sizeof(command),
			 "ffmpeg -loglevel error -y -f rawvideo -pix_fmt rgb24 -s %dx%d -r %d -i - "
			 "-c:v libx264 -colorspace bt709 -color_primaries bt709 -color_trc iec61966-2-1 -color_range tv "
			 "-vf scale=out_color_matrix=bt709:out_range=tv,format=%s '%s'",
			 width, height, rate, coding, path);
	return popen(command, "w");
}

static bool film_end(void) {
	if (recording == NOT_RECORDING) {
		return true;
	}
	char command[4096];
	snprintf(command, sizeof(command),
			 "ffmpeg -loglevel error -y -i '%s.exact.mov' -i '%s.view.mp4' -f s16le -ar %d -ac 2 -i '%s.pcm' "
			 "-map 0:v -map 2:a -c:v copy -c:a pcm_s16le '%s.mov' -map 1:v -map 2:a -c:v copy -c:a aac '%s.mp4' && "
			 "rm '%s.exact.mov' '%s.view.mp4' '%s.pcm'",
			 filmed, filmed, PCM_RATE, filmed, filmed, filmed, filmed, filmed, filmed);
	const bool closed = pclose(exact) == 0;
	const bool ok = pclose(view) == 0 && fclose(sound) == 0 && closed && system(command) == 0;
	recording = NOT_RECORDING;
	return ok;
}

static bool film_start(const char* path) {
	char name[4096];
	if (!film_end()) {
		return false;
	}
	snprintf(name, sizeof(name), "%s.pcm", path);
	sound = fopen(name, "wb");
	snprintf(name, sizeof(name), "%s.view.mp4", path);
	view = sound ? open_video_encoder(name, VIEW_WIDTH, VIEW_HEIGHT, VIEW_RATE, "yuv420p -crf 18") : NULL;
	snprintf(name, sizeof(name), "%s.exact.mov", path);
	exact = view ? open_video_encoder(name, SCREEN_WIDTH, SCREEN_HEIGHT, EXACT_RATE, "yuv444p -qp 0 -preset ultrafast") : NULL;
	if (exact == NULL) {
		return false;
	}
	drain_sound(NULL);
	filmed = strdup(path);
	say("INFO", "emulator", "record %s.mov %s.mp4", path, path);
	film_began = machine_clock_us();
	exact_frames = view_frames = 0;
	recording = RECORDING;
	return true;
}

static void say_row(const char* level, const char* row, int width) {
	char line[COLUMNS * 3 + 1];
	while (width > 0 && row[width - 1] == ' ') {
		width--;
	}
	line[cp437_to_utf8(row, (size_t)width, line, sizeof(line) - 1)] = 0;
	if (width > 0) {
		say(level, "screen", "%s", line);
	}
}

enum { NOT_SCROLLED = 0 };

static void log_screen_changes(void) {
	static TextScreen before, now;
	static char said[ROWS][COLUMNS + 1];
	static uint64_t next;
	static int shown[3];
	if (machine_clock_us() < next) {
		return;
	}
	next = machine_clock_us() + 100000;
	machine_capture_text(machine, &now);
	const MachinePicture picture = picture_shown();
	const int showing[3] = {now.height != 0, now.height ? now.width : picture.width, now.height ? now.height : picture.height};
	if (memcmp(showing, shown, sizeof(shown)) != 0 && showing[1] != 0) {
		memcpy(shown, showing, sizeof(shown));
		say("INFO", "video", "%s %dx%d", showing[0] ? "text" : "graphics", showing[1], showing[2]);
	}
	int up = NOT_SCROLLED;
	for (int by = 1; by < now.height && up == NOT_SCROLLED && memcmp(now.rows, before.rows, sizeof(now.rows)) != 0; by++) {
		if (memcmp(now.rows, before.rows + by, (size_t)(now.height - by) * sizeof(now.rows[0])) == 0) {
			up = by;
		}
	}
	memmove(said, said + up, (size_t)(ROWS - up) * sizeof(said[0]));
	memset(said + ROWS - up, 0, (size_t)up * sizeof(said[0]));
	for (int y = 0; y < now.height; y++) {
		const bool settled = y + up < ROWS && memcmp(now.rows[y], before.rows[y + up], sizeof(now.rows[y])) == 0;
		if (settled && memcmp(now.rows[y], said[y], sizeof(now.rows[y])) != 0) {
			memcpy(said[y], now.rows[y], sizeof(now.rows[y]));
			say_row("INFO", now.rows[y], now.width);
		}
	}
	before = now;
}

static void step(void) {
	const MachineState state = machine_step(machine);
	if (recording == RECORDING) {
		film_step();
	}
	log_screen_changes();
	if (state == MACHINE_RESET) {
		machine_reset(machine);
	} else if (state != MACHINE_RUNNING) {
		const MachineStop* stop = machine_stop(machine);
		say("ERROR", "emulator", "machine stopped: %s", stop ? stop->reason : "off");
		stopped = true;
	}
}

static void run_for(uint64_t ms) {
	const uint64_t end = machine_clock_us() + ms * 1000;
	while (!stopped && machine_clock_us() < end) {
		step();
	}
}

static void show_text(void) {
	TextScreen* text = calloc(1, sizeof(*text));
	machine_capture_text(machine, text);
	for (int y = 0; y < text->height; y++) {
		say_row("ERROR", text->rows[y], text->width);
	}
	free(text);
}

static bool on_screen(const char* wanted) {
	TextScreen* text = calloc(1, sizeof(*text));
	machine_capture_text(machine, text);
	bool found = false;
	for (int y = 0; y < text->height && !found; y++) {
		text->rows[y][text->width] = 0;
		found = strstr(text->rows[y], wanted) != NULL;
	}
	free(text);
	return found;
}

static const char* path_from_start(const char* path) {
	if (path == NULL || path[0] == '/') {
		return path;
	}
	char* whole = malloc(strlen(start_folder) + strlen(path) + 2);
	sprintf(whole, "%s/%s", start_folder, path);
	return whole;
}

static bool picture_is(const char* size) {
	const MachinePicture p = picture_shown();
	char now[32];
	snprintf(now, sizeof(now), "%dx%d", p.width, p.height);
	return strcmp(now, size) == 0;
}

static uint32_t hash_more(uint32_t value, const uint8_t* at, size_t size) {
	for (size_t i = 0; i < size; i++) {
		value = (value ^ at[i]) * 16777619u;
	}
	return value;
}

static uint32_t hash_bytes(const uint8_t* at, size_t size) { return hash_more(2166136261u, at, size); }

static uint32_t hash_ram(void) {
	uint32_t value = 2166136261u;
	for (uint32_t at = 0; at < RAM; at += 4096) {
		value = hash_more(value, arena + cpui386_phys_to_host(at), 4096);
	}
	return value;
}

static bool wait_until(uint64_t ms, bool (*shown)(const char*), const char* wanted) {
	const uint64_t end = machine_clock_us() + ms * 1000;
	while (!stopped && !shown(wanted)) {
		if (machine_clock_us() > end) {
			say("ERROR", "script", "never shown: %s", wanted);
			show_text();
			return false;
		}
		run_for(50);
	}
	return true;
}

static enum { STILL_NOT_STARTED, STILL_TIMED } still;
static bool still_for(const char* quiet) {
	static uint32_t last;
	static uint64_t since;
	const uint32_t now = hash_bytes((const uint8_t*)screen, sizeof(screen));
	if (now != last || still == STILL_NOT_STARTED) {
		still = STILL_TIMED;
		last = now;
		since = machine_clock_us();
	}
	return machine_clock_us() - since >= strtoull(quiet, NULL, 10) * 1000;
}

static bool shot(const char* path) {
	const MachinePicture p = picture_shown();
	FILE* out = fopen(path, "wb");
	if (out == NULL) {
		return false;
	}
	fprintf(out, "P6\n%d %d\n255\n", p.width, p.height);
	for (int y = 0; y < p.height; y++) {
		for (int x = 0; x < p.width; x++) {
			const uint32_t rgb = framebuffer_rgb888(
				screen[(size_t)(p.y + y) * SCREEN_WIDTH + (size_t)(p.x + x)]);
			fputc((int)(rgb >> 16 & 255), out);
			fputc((int)(rgb >> 8 & 255), out);
			fputc((int)(rgb & 255), out);
		}
	}
	return fclose(out) == 0;
}

enum { SHIFT = 256, ALTGR = 512 };
static bool german;
static int key_of(char c) {
	static const char* const rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
	static const int first[] = {2, 16, 30, 44};
	const char low = (char)tolower(c);
	char found = low;
	if (german && (low == 'y' || low == 'z')) {
		found = low == 'y' ? 'z' : 'y';
	}
	for (int i = 0; i < 4; i++) {
		const char* at = found ? strchr(rows[i], found) : NULL;
		if (at != NULL) {
			return (first[i] + (int)(at - rows[i])) | (isupper(c) ? SHIFT : 0);
		}
	}
	switch (c) {
		case '\r': return 28;
		case '\t': return 15;
		case ' ': return 57;
		case ',': return 51;
		case '.': return 52;
		case ':': return german ? SHIFT | 52 : SHIFT | 39;
		case '\\': return german ? ALTGR | 12 : 43;
		case '/': return german ? SHIFT | 8 : 53;
		case '-': return german ? 53 : 12;
		case '=': return german ? SHIFT | 11 : 13;
		case '*': return german ? SHIFT | 27 : SHIFT | 9;
		case '+': return german ? 27 : SHIFT | 13;
		case '>': return german ? SHIFT | 86 : SHIFT | 52;
		case '%': return SHIFT | 6;
		case '"': return german ? SHIFT | 3 : SHIFT | 40;
		default: fprintf(stderr, "no key for %c\n", c); exit(2);
	}
}
static void send_key(int code, int down) {
	machine_key(machine, down, code);
	run_for(30);
}
static bool move_mouse(const char* order) {
	int dx, dy, buttons;
	if (sscanf(order, "%d,%d,%d", &dx, &dy, &buttons) != 3) {
		return false;
	}
	do {
		const int x = dx < -127 ? -127 : dx > 127 ? 127 : dx;
		const int y = dy < -127 ? -127 : dy > 127 ? 127 : dy;
		machine_mouse(machine, x, y, 0, buttons);
		run_for(30);
		dx -= x;
		dy -= y;
	} while (dx != 0 || dy != 0);
	return true;
}
static void type(const char* text) {
	for (; *text; text++) {
		char c = *text;
		if (c == '\\' && text[1] == 'r') {
			c = '\r';
			text++;
		} else if (c == '\\' && text[1] == '\\') {
			text++;
		}
		const int key = key_of(c);
		if (key & SHIFT) send_key(42, 1);
		if (key & ALTGR) send_key(100, 1);
		send_key(key & 255, 1);
		send_key(key & 255, 0);
		if (key & ALTGR) send_key(100, 0);
		if (key & SHIFT) send_key(42, 0);
	}
}

static bool command(char* line) {
	line[strcspn(line, "\n")] = 0;
	char* rest = strchr(line, ' ');
	if (rest != NULL) {
		*rest++ = 0;
	} else {
		rest = line + strlen(line);
	}
	if (line[0] == 0 || line[0] == '#') {
		return true;
	}
	if (strcmp(line, "wait") == 0) {
		run_for(strtoull(rest, NULL, 10));
	} else if (strcmp(line, "until") == 0 || strcmp(line, "picture") == 0 || strcmp(line, "still") == 0) {
		char* wanted = NULL;
		const uint64_t ms = strtoull(rest, &wanted, 10);
		still = STILL_NOT_STARTED;
		if (!wait_until(ms, line[0] == 'u' ? on_screen : line[0] == 'p' ? picture_is : still_for, wanted + 1)) {
			return false;
		}
	} else if (strcmp(line, "type") == 0) {
		type(rest);
	} else if (strcmp(line, "keys") == 0) {
		for (char* at = strtok(rest, ","); at != NULL; at = strtok(NULL, ",")) {
			const int code = atoi(at);
			send_key(code < 0 ? -code : code, code > 0);
		}
	} else if (strcmp(line, "mouse") == 0) {
		if (!move_mouse(rest)) {
			say("ERROR", "script", "mouse needs DX,DY,BUTTONS, not %s", rest);
			return false;
		}
	} else if (strcmp(line, "german") == 0) {
		german = atoi(rest) != 0;
	} else if (strcmp(line, "floppy") == 0) {
		const bool out = strcmp(rest, "-") == 0;
		FILE* file = out ? NULL : open_discarding_writes(path_from_start(rest), "r+b");
		if ((file == NULL && !out) || emulink_set_floppy(machine_pc(machine)->emulink, 0, file, 1) != 0) {
			say("ERROR", "script", "no floppy %s", rest);
			return false;
		}
	} else if (strcmp(line, "shot") == 0) {
		if (!shot(path_from_start(rest))) {
			say("ERROR", "script", "no picture file %s", rest);
			return false;
		}
	} else if (strcmp(line, "record") == 0) {
		if (record_path != NULL && !(strcmp(rest, "stop") == 0 ? film_end() : film_start(record_path))) {
			say("ERROR", "script", "no recording %s", record_path);
			return false;
		}
	} else if (strcmp(line, "memory") == 0) {
		FILE* out = fopen(path_from_start(rest), "wb");
		bool kept = out != NULL;
		for (uint32_t at = 0; kept && at < RAM; at += 4096) {
			kept = fwrite(arena + cpui386_phys_to_host(at), 4096, 1, out) == 1;
		}
		if (out == NULL || fclose(out) != 0 || !kept) {
			say("ERROR", "script", "no memory file %s", rest);
			return false;
		}
	} else if (strcmp(line, "text") == 0) {
		show_text();
	} else if (strcmp(line, "reset") == 0) {
		machine_reset(machine);
	} else if (strcmp(line, "speed") == 0) {
		const uint64_t hz = strtoull(rest, NULL, 10);
		if (hz == 0) {
			say("ERROR", "script", "no speed %s", rest);
			return false;
		}
		machine_set_rate(machine, hz);
	} else {
		say("ERROR", "script", "unknown command %s", line);
		return false;
	}
	return !stopped;
}

static FILE* written;
static void write_program(const char* path, unsigned long long ran) {
	static const char* between = "";
	fprintf(written, "%s\"%s\": %llu", between, strncmp(path, "./", 2) == 0 ? path + 2 : path, ran);
	between = ", ";
}

static const char* option(int argc, char** argv, const char* name) {
	for (int i = 6; i + 1 < argc; i += 2) {
		if (strcmp(argv[i], name) == 0) {
			return argv[i + 1];
		}
	}
	return NULL;
}

static bool start_mt32(const char* path) {
	FILE* file = fopen(path, "rb");
	char magic[4];
	uint32_t length = 0;
	uint32_t crc = 0;
	const bool headed = file != NULL && fread(magic, 4, 1, file) == 1 && memcmp(magic, "MT32", 4) == 0 &&
						fread(&length, 4, 1, file) == 1 && fread(&crc, 4, 1, file) == 1;
	void* image = headed ? malloc(length) : NULL;
	const bool ok = image != NULL && fread(image, length, 1, file) == 1 &&
					crc32(0, image, length) == crc && mt32_start(image, length);
	if (file != NULL) {
		fclose(file);
	}
	return ok;
}

int main(int argc, char** argv) {
	int mode = -1;
	for (int i = 0; argc > 1 && i < 4; i++) {
		if (strcmp(argv[1], modes[i]) == 0) {
			mode = i;
		}
	}
	if (mode < 0 || argc < 6 || argc % 2 != 0) {
		fprintf(stderr, "%s install|interpret|run|check BIOS VGABIOS DISK SCRIPT [--modules FOLDER] [--places FILE] [--steps FILE] [--pictures FOLDER] [--delay CLOCKS] [--floppy FILE] [--mt32 FILE] [--record FILE] [--report FILE] [--log debug]\n", argv[0]);
		return 2;
	}
	const char* modules = option(argc, argv, "--modules");
	const char* places = option(argc, argv, "--places");
	const char* pictures = option(argc, argv, "--pictures");
	const char* ends = option(argc, argv, "--steps");
	const char* delayed = option(argc, argv, "--delay");
	delay = delayed ? atoi(delayed) : 0;
	fast_replays = replaying = ends != NULL && mode == INTERPRET;
	step_ends = ends ? fopen(ends, replaying ? "rb" : "wb") : NULL;
	if (ends != NULL && step_ends == NULL) {
		perror(ends);
		return 2;
	}
	record_path = option(argc, argv, "--record");
	const char* synth = option(argc, argv, "--mt32");
	if (synth != NULL && !start_mt32(synth)) {
		fprintf(stderr, "no MT-32 image %s\n", synth);
		return 2;
	}
	debugging = option(argc, argv, "--log") != NULL;
	const char* report = getcwd(start_folder, sizeof(start_folder)) ? path_from_start(option(argc, argv, "--report")) : NULL;
	const bool translated = mode == RUN || mode == CHECK;
	if (translated != (modules != NULL)) {
		fprintf(stderr, "%s runs %s --modules\n", argv[1], translated ? "with" : "without");
		return 2;
	}
	char empty[] = "/tmp/tiny386-bart-XXXXXX";
	FILE* script = fopen(argv[5], "r");
	const char* disk = getcwd(start_folder, sizeof(start_folder)) ? path_from_start(argv[4]) : NULL;
	if (script == NULL || disk == NULL || (!translated && mkdtemp(empty) == NULL) ||
		chdir(translated ? modules : empty) != 0) {
		perror(script ? "folder" : argv[5]);
		return 2;
	}
	if (translated) {
		if (mode == CHECK) {
			setenv("BART_CHECK", "1", 1);
		}
		if (places != NULL) {
			setenv("BART_RV_SITES", path_from_start(places), 1);
		}
	} else {
		rmdir(empty);
	}
	setvbuf(stdout, NULL, _IOLBF, 0);
	writable_disk = mode == INSTALL ? disk : NULL;
	arena = low_memory(RAM + VRAM);
	MachineConfig config = {.hardware = {.bios = path_from_start(argv[2]),
										 .vga_bios = path_from_start(argv[3]),
										 .floppy = path_from_start(option(argc, argv, "--floppy")),
										 .mem_size = RAM,
										 .vga_mem_size = VRAM,
										 .width = SCREEN_WIDTH,
										 .height = SCREEN_HEIGHT,
										 .text_rows = 25,
										 .cpu_gen = 3,
										 .fill_cmos = 1,
										 .sound = SOUND_SBPRO},
							.boot = {.disk = disk, .fpu = true},
							.hold_reset = true};
	machine = arena ? machine_new(&config, ignore_redraw, NULL, screen) : NULL;
	if (machine == NULL || machine_boot(machine, config.boot) != MACHINE_BOOT_OK) {
		say("ERROR", "emulator", "no machine");
		return 2;
	}
	framebuffer_listen(machine_framebuffer(machine), picture_offered, NULL);
	char line[1024];
	bool script_controls_recording = false;
	while (fgets(line, sizeof(line), script) != NULL) {
		script_controls_recording |= strncmp(line, "record", 6) == 0;
	}
	rewind(script);
	if (record_path != NULL && !script_controls_recording && !film_start(record_path)) {
		say("ERROR", "emulator", "no recording %s", record_path);
		return 2;
	}
	say("INFO", "emulator", "%s %s", argv[1], argv[5]);
	struct timespec began, ended;
	clock_gettime(CLOCK_MONOTONIC, &began);
	bool ok = true;
	int pictured = 0;
	while (ok && fgets(line, sizeof(line), script) != NULL) {
		line[strcspn(line, "\r\n")] = 0;
		say("INFO", "script", "%s", line);
		ok = command(line);
		if (pictures != NULL) {
			char name[4096];
			snprintf(name, sizeof(name), "%s/%02d.ppm", path_from_start(pictures), pictured++);
			ok &= shot(name);
		}
	}
	clock_gettime(CLOCK_MONOTONIC, &ended);
	if (!film_end()) {
		say("ERROR", "emulator", "no recording %s", filmed);
		ok = false;
	}
	unsigned long long checked = 0, mismatches = 0;
	if (translated) {
		bart_totals(&checked, &mismatches);
	}
	if (mode == RUN && insns_native == 0) {
		say("ERROR", "emulator", "no translated instruction ran");
		ok = false;
	}
	if (step_ends != NULL && ((replaying && (steps_apart != 0 || fgetc(step_ends) != EOF)) || fclose(step_ends) != 0)) {
		say("ERROR", "emulator", "%u of %u CPU steps ended at another clock", steps_apart, steps);
		ok = false;
	}
	if (mode == CHECK && (checked == 0 || mismatches != 0)) {
		say("ERROR", "emulator", checked ? "translated code differs from the interpreter" : "no translated instruction was compared");
		ok = false;
	}
	const double seconds = (double)(ended.tv_sec - began.tv_sec) + (double)(ended.tv_nsec - began.tv_nsec) / 1e9;
	say("INFO", "emulator", "wall clock %.0fms guest clock %llums translated %llu instr interpreted %llu instr",
		seconds * 1000, (unsigned long long)(machine_clock_us() / 1000), (unsigned long long)insns_native,
		(unsigned long long)insns_interp);
	written = report ? fopen(report, "w") : NULL;
	if (written != NULL) {
		fprintf(written,
				"{\"mode\": \"%s\", \"ok\": %s, \"guest-ms\": %llu, \"clocks\": %llu, \"ram\": \"%08x\", \"video\": \"%08x\", "
				"\"translated\": %llu, \"interpreted\": %llu, \"rv32\": %llu, \"checked\": %llu, "
				"\"mismatches\": %llu, \"steps\": %u, \"latest\": %lld, \"seconds\": %.2f, \"programs\": {",
				argv[1], ok ? "true" : "false", (unsigned long long)(machine_clock_us() / 1000),
				(unsigned long long)machine_clocks(machine), hash_ram(), hash_bytes(arena + RAM, VRAM),
				(unsigned long long)insns_native, (unsigned long long)insns_interp, bart_rv_retired, checked, mismatches, steps, (long long)latest, seconds);
		if (translated) {
			bart_programs(write_program);
		}
		fputs("}}\n", written);
	}
	if (report != NULL && (written == NULL || fclose(written) != 0)) {
		say("ERROR", "emulator", "no report %s", report);
		ok = false;
	}
	return ok ? 0 : 1;
}
