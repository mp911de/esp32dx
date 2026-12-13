#include "machine.h"

#include <errno.h>
#include <setjmp.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "allocation.h"
#include "exchange.h"
#include "screen.h"
#include "storage-io.h"

enum {
	SOUND_RATE = 44100,
	SPEAKER_EDGES = 256,
	SPEAKER_LEVEL = 3072,
	PIT_CONTROL = 3,
	PIT_POST_BEEP_CHANNEL2 = 0xB6,
};

typedef struct {
	uint64_t frame;
	int level;
} SpeakerEdge;

#define MHZ(mhz, read, write)                           \
	{                                                   \
		#mhz "mhz", (mhz) * 1000000ULL, { read, write } \
	}

static const MachineSpeed speeds[] = {{"default", 58000000ULL, {0, 0}},
									  MHZ(16, 0, 1),
									  MHZ(25, 0, 0),
									  MHZ(33, 0, 0),
									  MHZ(40, 0, 1)};

struct Machine {
	PC* pc;
	ExchangeDisc* cdrom;
	int width;
	int height;
	int force_8dm;
	int fill_cmos;
	GuestNet network;
	MachineBoot boot;
	MemoryWaits waits;
	int boot_order;
	uint64_t hz;
	uint64_t slice_clocks;
	uint64_t produced;
	uint32_t slice_us;
	bool hold_reset;
	MachineState state;
	MachineStop stop;
	uint64_t start_us;
	uint64_t slices;
	uint64_t clock;
	uint64_t slice_end;
	uint32_t slice_remainder;
	uint32_t slice_end_fraction;
	uint64_t step_clock;
	GuestClock timers;
	uint64_t step_end;
	uint64_t event_clock;
	uint64_t time_base_ns;
	uint64_t sound_frame;
	uint64_t sound_shortfall;
	int speaker_input;
	int dac_input;
	int speaker_level;
	unsigned speaker_head;
	unsigned speaker_count;
	SpeakerEdge speaker_edges[SPEAKER_EDGES];
	int buttons;
	int control;
	bool picture_due;
	Picture own_picture;
	Picture* picture;
};

static jmp_buf* guard;
static Machine* speaking;
static Machine* timed;

_Noreturn void machine_core_abort(void);
_Noreturn void machine_core_exit(int status);
_Noreturn void machine_core_assert(const char* file, int line,
								   const char* function, const char* condition);
_Noreturn void machine_core_assert_rtn(const char* function, const char* file,
									   int line, const char* condition);

_Noreturn void machine_core_abort(void) {
	if (guard) {
		longjmp(*guard, 1);
	}
	abort();
}

_Noreturn void machine_core_exit(int status) {
	(void)status;
	machine_core_abort();
}

_Noreturn void machine_core_assert(const char* file, int line,
								   const char* function,
								   const char* condition) {
	(void)fprintf(stderr, "Guest assertion: %s:%d %s: %s\n", file, line,
				  function != NULL ? function : "", condition);
	machine_core_abort();
}

_Noreturn void machine_core_assert_rtn(const char* function, const char* file,
									   int line, const char* condition) {
	machine_core_assert(file, line, function, condition);
}

int machine_guard(MachineGuarded* run, void* argument) {
	jmp_buf here;
	jmp_buf* outer = guard;
	guard = &here;
	if (setjmp(here)) {
		guard = outer;
		return 1;
	}
	run(argument);
	guard = outer;
	return 0;
}

const MachineSpeed* machine_speed(const char* name) {
	for (size_t index = 0; index < sizeof(speeds) / sizeof(speeds[0]);
		 index++) {
		if (strcmp(speeds[index].name, name) == 0) {
			return &speeds[index];
		}
	}
	return NULL;
}

typedef struct {
	Machine* machine;
	MachineConfig* config;
	SimpleFBDrawFunc* redraw;
	void* redraw_data;
	uint32_t* pixels;
	const char* cdrom_folder;
} Construction;

static void retrace(void* opaque) {
	Machine* machine = opaque;
	machine->picture_due = true;
}

static void construct(void* argument) {
	Construction* construction = argument;
	Machine* machine = construction->machine;
	MachineConfig* config = construction->config;
	config->pc.disks[0] = config->boot.disk;
	config->pc.retrace = retrace;
	config->pc.retrace_data = machine;
	machine->pc =
		pc_new(construction->redraw, construction->redraw_data,
			   (uint8_t*)construction->pixels, &config->pc, &machine->timers);
	if (config->pc.disks[2] == NULL) {
		ide_attach_cd(machine->pc->ide2, 0, NULL);
	}
	if (construction->cdrom_folder != NULL &&
		machine_cdrom(machine, construction->cdrom_folder) != 0) {
		machine_core_abort();
	}
	machine->width = config->pc.width;
	machine->height = config->pc.height;
	machine->force_8dm = config->pc.vga_force_8dm;
	machine->fill_cmos = config->pc.fill_cmos;
	machine->boot_order = config->boot_order;
	machine->boot = config->boot;
	if (machine->hold_reset) {
		machine->state = MACHINE_RESET;
	} else {
		machine_reset(machine);
	}
}

static void dac_write(void* opaque, int level);
static uint64_t read_clock(void* opaque);
static void head_changed(void* opaque);

Machine* machine_new(MachineConfig* config, SimpleFBDrawFunc* redraw,
					 void* redraw_data, uint32_t* pixels) {
	Machine* machine = calloc(1, sizeof(*machine));
	if (!machine) {
		return NULL;
	}
	machine->slice_us = config->slice_us ? config->slice_us : MACHINE_SLICE_US;
	machine->hold_reset = config->hold_reset;
	MachineConfig settings = *config;
	const char* folder = NULL;
	if (settings.pc.iscd[2] && settings.pc.disks[2] != NULL) {
		struct stat details;
		if (storage_stat(settings.pc.disks[2], &details) == 0 &&
			S_ISDIR(details.st_mode)) {
			folder = settings.pc.disks[2];
			settings.pc.disks[2] = NULL;
		}
	}
	Construction construction = {machine,     &settings, redraw,
								 redraw_data, pixels,    folder};
	void* checkpoint = storage_startup_checkpoint();
	machine->timers.now = (uint64_t)get_uticks() * 1000;
	machine_allocations_begin();
	if (machine_guard(construct, &construction)) {
		exchange_disc_close(machine->cdrom);
		storage_startup_rollback(checkpoint);
		machine_allocations_rollback();
		free(machine);
		return NULL;
	}
	machine_allocations_commit();
	machine->picture = config->picture;
	if (machine->picture == NULL) {
		machine->picture = &machine->own_picture;
		picture_init(machine->picture, pixels, (size_t)machine->width);
	}
	speaking = machine;
	sb16_set_dac(machine->pc->sb16, dac_write, machine);
	return machine;
}

static void speaker_pop(Machine* machine) {
	machine->speaker_level =
		machine->speaker_edges[machine->speaker_head].level;
	machine->speaker_head = (machine->speaker_head + 1) % SPEAKER_EDGES;
	machine->speaker_count--;
}

static uint64_t cpu_clock(const Machine* machine) {
	return machine->step_clock +
		   ((uint32_t)*machine->timers.counter - machine->timers.start);
}

static uint64_t read_clock(void* opaque) {
	const Machine* machine = opaque;
	const uint64_t clocks = cpu_clock(machine);
	const uint64_t hz = machine->hz;
	return machine->time_base_ns + clocks / hz * 1000000000 +
		   clocks % hz * 1000000000 / hz;
}

static uint64_t deadline(const Machine* machine, uint64_t due) {
	if (due <= machine->time_base_ns) {
		return 0;
	}
	const uint64_t ns = due - machine->time_base_ns;
	const uint64_t hz = machine->hz;
	return ns / 1000000000 * hz +
		   (ns % 1000000000 * hz + 999999999) / 1000000000;
}

static void set_limit(Machine* machine) {
	uint64_t end = machine->event_clock;
	uint64_t clocks = end > machine->step_clock ? end - machine->step_clock : 0;
	machine->timers.limit = clocks < UINT32_MAX ? (uint32_t)clocks : UINT32_MAX;
}

static void head_changed(void* opaque) {
	Machine* machine = opaque;
	GuestTimer* head = machine->timers.head;
	uint64_t end = head ? deadline(machine, head->due) : UINT64_MAX;
	machine->event_clock = end;
	if (machine->step_end) {
		set_limit(machine);
		if (end < machine->step_end) {
			const uint64_t now = cpu_clock(machine);
			machine->step_end = end;
			cpui386_reschedule(machine->pc->cpu,
							   end > now ? (int)(end - now) : 0);
		}
	}
}

static void speaker_edge(Machine* machine) {
	const uint64_t frame = cpu_clock(machine) * SOUND_RATE / machine->hz;
	const int level =
		machine->speaker_input * SPEAKER_LEVEL + machine->dac_input;
	const unsigned tail = machine->speaker_head + machine->speaker_count;
	SpeakerEdge* last = &machine->speaker_edges[(tail - 1) % SPEAKER_EDGES];
	if (machine->speaker_count && last->frame == frame) {
		last->level = level;
		return;
	}
	if (machine->speaker_count == SPEAKER_EDGES) {
		speaker_pop(machine);
	}
	machine->speaker_edges[tail % SPEAKER_EDGES] = (SpeakerEdge){frame, level};
	machine->speaker_count++;
}

static void dac_write(void* opaque, int level) {
	Machine* machine = opaque;
	if (machine->dac_input != level) {
		machine->dac_input = level;
		speaker_edge(machine);
	}
}

void machine_speaker_write(void* speaker, uint32_t value) {
	pcspk_ioport_write(speaker, value);
	Machine* machine = speaking;
	const int input = (value & 3) == 2;
	if (machine && machine->pc->pcspk == speaker &&
		input != machine->speaker_input) {
		machine->speaker_input = input;
		speaker_edge(machine);
	}
}

int machine_guest_us(uint64_t* us) {
	if (timed == NULL) {
		return 0;
	}
	*us = clock_now(&timed->timers) / 1000;
	return 1;
}

int machine_guest_clock(uint64_t* clocks, uint64_t* hz) {
	if (timed == NULL) {
		return 0;
	}
	*clocks = cpu_clock(timed);
	*hz = timed->hz;
	return 1;
}

static void slice(void* argument) {
	Machine* machine = argument;
	PC* pc = machine->pc;
	if (pc->reset_request) {
		pc->reset_request = 0;
		if (machine->hold_reset) {
			machine->state = MACHINE_RESET;
			return;
		}
		machine_reset(machine);
	}
	if (machine->clock >= machine->event_clock) {
		timer_dispatch(&machine->timers);
	}
	if (pc->enable_serial) {
		u8250_update(pc->serial);
	}
	kbd_step(pc->i8042);
	ne2000_step(pc->ne2000);
	machine->slice_end += machine->slice_clocks;
	machine->slice_end_fraction += machine->slice_remainder;
	if (machine->slice_end_fraction >= 1000000) {
		machine->slice_end++;
		machine->slice_end_fraction -= 1000000;
	}
	while (machine->clock < machine->slice_end) {
		const uint64_t end = machine->event_clock < machine->slice_end
								 ? machine->event_clock
								 : machine->slice_end;
		machine->step_end = end;
		machine->step_clock = machine->clock;
		machine->timers.start = (uint32_t)*machine->timers.counter;
		set_limit(machine);
		cpui386_step(pc->cpu, (int)(end - machine->clock));
		machine->step_end = 0;
		if (cpui386_shutdown(pc->cpu)) {
			pc->reset_request = 1;
			break;
		}
		const uint32_t done =
			(uint32_t)*machine->timers.counter - machine->timers.start;
		machine->clock = done ? machine->clock + done : end;
		machine->step_clock = machine->clock;
		machine->timers.start = (uint32_t)*machine->timers.counter;
		if (machine->clock >= machine->event_clock) {
			timer_dispatch(&machine->timers);
		}
		machine_draw(machine);
	}
	sb16_dma_sync(pc->sb16);
}

MachineState machine_step(Machine* machine) {
	if (machine->state != MACHINE_RUNNING) {
		return machine->state;
	}
	if (machine_guard(slice, machine)) {
		CPUI386_State state;
		cpui386_get_state(machine->pc->cpu, &state);
		machine->stop = (MachineStop){"CPU core abort", state.seg[1], state.ip};
		machine->state = MACHINE_STOPPED;
	} else {
		ps2_mouse_event(machine->pc->mouse, 0, 0, 0, machine->buttons);
	}
	machine->slices++;
	machine_clock_wait(machine->start_us + machine->slices * machine->slice_us);
	if (machine->state == MACHINE_RUNNING) {
		machine_draw(machine);
		if (machine->pc->shutdown_state == 8) {
			machine->state = MACHINE_OFF;
		}
	}
	return machine->state;
}

bool machine_picture_due(const Machine* machine) {
	return machine->picture_due;
}

static void publish(Machine* machine) {
	const MachinePicture shown = machine_picture(machine);
	picture_draw_end(machine->picture, shown.x, shown.y, shown.width,
					 shown.height);
}

bool machine_draw(Machine* machine) {
	if (!machine->picture_due || !picture_draw_begin(machine->picture)) {
		return false;
	}
	PC* pc = machine->pc;
	vga_refresh(pc->vga, pc->redraw, pc->redraw_data, pc->full_update != 0);
	if (pc->full_update == 2) {
		pc->full_update = 0;
	}
	machine->picture_due = false;
	publish(machine);
	return true;
}

bool machine_text(Machine* machine, struct TextScreen* screen) {
	if (!picture_draw_begin(machine->picture)) {
		return false;
	}
	capture_text_sized(machine->pc, machine->picture->canvas, machine->width,
					   machine->height, screen);
	publish(machine);
	return true;
}

bool machine_text_take(Machine* machine, _Atomic(struct TextScreen*)* request) {
	if (atomic_load(request) == NULL || !picture_draw_begin(machine->picture)) {
		return false;
	}
	struct TextScreen* screen = atomic_exchange(request, NULL);
	if (screen != NULL) {
		capture_text_sized(machine->pc, machine->picture->canvas,
						   machine->width, machine->height, screen);
	}
	publish(machine);
	return screen != NULL;
}

Picture* machine_picture_source(Machine* machine) { return machine->picture; }

const MachineStop* machine_stop(const Machine* machine) {
	return machine->state == MACHINE_STOPPED ? &machine->stop : NULL;
}

const MachineSpeed* machine_clock(const Machine* machine) {
	return machine->boot.clock;
}

MemoryWaits machine_waits(const Machine* machine) { return machine->waits; }

static int machine_disk(Machine* machine, const char* path);

int machine_boot(Machine* machine, MachineBoot boot) {
	if (boot.disk != machine->boot.disk &&
		(!boot.disk || !machine->boot.disk ||
		 strcmp(boot.disk, machine->boot.disk)) &&
		machine_disk(machine, boot.disk) != 0) {
		return -1;
	}
	GuestClock* timers = &machine->timers;
	machine->time_base_ns = clock_now(timers);
	if (!boot.clock) {
		boot.clock = &speeds[0];
	}
	machine->waits = boot.memory ? *boot.memory : boot.clock->memory;
	boot.memory = &machine->waits;
	machine->boot = boot;
	machine->hz = boot.clock->clock_hz;
	const uint64_t slice = machine->hz * machine->slice_us;
	machine->slice_clocks = slice / 1000000;
	machine->slice_remainder = slice % 1000000;
	machine->clock = machine->step_clock = machine->step_end = 0;
	machine->slice_end = machine->slice_end_fraction = machine->slices = 0;
	machine->produced = machine->sound_frame = 0;
	machine->speaker_input = machine->dac_input = machine->speaker_level = 0;
	machine->speaker_head = machine->speaker_count = 0;
	timers->opaque = machine;
	timers->sample = read_clock;
	timers->changed = head_changed;
	timers->start = (uint32_t)*timers->counter;
	head_changed(machine);
	PC* pc = machine->pc;
	sb16_audio_boot(pc->sb16, machine->time_base_ns);
	if (machine->boot_order) {
		cmos_set(pc->cmos, 0x3d, (uint8_t)machine->boot_order);
	}
	i8254_ioport_write(pc->pit, PIT_CONTROL, PIT_POST_BEEP_CHANNEL2);
	pc_boot(pc, machine->hz, machine->waits.read_wait,
			machine->waits.write_wait, boot.fpu, machine->fill_cmos);
	pc->boot_start_time = (uint32_t)(machine->time_base_ns / 1000);
	pc->reset_request = pc->shutdown_state = 0;
	memset(pc->vga_mem, 0, pc->vga_mem_size);
	timed = machine;
	machine->start_us = machine_clock_us();
	if (machine->hold_reset) {
		pc->full_update = 2;
		machine->picture_due = true;
	}
	machine->state = MACHINE_RUNNING;
	return 0;
}

void machine_reset(Machine* machine) {
	(void)machine_boot(machine, machine->boot);
}

bool machine_audio_due(Machine* machine) {
	return machine_sound_due(&machine->produced,
							 machine->slices * machine->slice_us);
}

bool machine_sound_due(uint64_t* produced, uint64_t elapsed_us) {
	if (elapsed_us * MACHINE_SOUND_RATE / 1000000 - *produced <
		MACHINE_SOUND_FRAMES) {
		return false;
	}
	*produced += MACHINE_SOUND_FRAMES;
	return true;
}

uint64_t machine_sound_shortfall(const Machine* machine) {
	return machine->sound_shortfall;
}

void machine_sound(Machine* machine, int16_t* stereo, unsigned int frames) {
	memset(stereo, 0, (size_t)frames * 4);
	for (unsigned int done = 0; done < frames;) {
		unsigned int count = frames - done < TINY386_MIXER_FRAMES
								 ? frames - done
								 : TINY386_MIXER_FRAMES;
		unsigned int written = mixer_callback(
			machine->pc, (uint8_t*)(stereo + done * 2), (int)count * 4);
		machine->sound_shortfall += count - written;
		done += count;
	}
	for (unsigned int frame = 0; frame < frames; frame++) {
		while (machine->speaker_count &&
			   machine->speaker_edges[machine->speaker_head].frame <=
				   machine->sound_frame) {
			speaker_pop(machine);
		}
		machine->sound_frame++;
		for (int channel = 0; machine->speaker_level && channel < 2;
			 channel++) {
			int16_t* sample = &stereo[frame * 2 + channel];
			const int sum = *sample + machine->speaker_level;
			*sample = (int16_t)(sum > INT16_MAX   ? INT16_MAX
								: sum < INT16_MIN ? INT16_MIN
												  : sum);
		}
	}
}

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
		machine->control =
			down ? machine->control | side : machine->control & ~side;
	}
	if (code == KEY_SYSRQ) {
		ps2_put_keycode(keyboard, down,
						down ? PS2_SHIFT_PREFIXED : PS2_PRINT_SCREEN);
		ps2_put_keycode(keyboard, down,
						down ? PS2_PRINT_SCREEN : PS2_SHIFT_PREFIXED);
	} else if (code == KEY_PAUSE && down && machine->control) {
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
	machine->buttons = buttons;
	ps2_mouse_event(machine->pc->mouse, dx, dy, dz, buttons);
}

typedef struct {
	Machine* machine;
	const char* path;
	int result;
} DiskChange;

static void change_disk(void* argument) {
	DiskChange* change = argument;
	PC* pc = change->machine->pc;
	change->result = ide_change_hd(pc->ide, 0, change->path);
}

static int machine_disk(Machine* machine, const char* path) {
	DiskChange change = {machine, path, -1};
	storage_lock();
	const int aborted = machine_guard(change_disk, &change);
	storage_unlock();
	return aborted ? -1 : change.result;
}

int machine_floppy(Machine* machine, const char* path, bool read_write) {
	if (path == NULL) {
		return emulink_set_floppy(machine->pc->emulink, 0, NULL, 0);
	}
	FILE* file = fopen(path, read_write ? "r+b" : "rb");
	return machine_floppy_opened(machine, file, read_write);
}

int machine_floppy_opened(Machine* machine, FILE* file, bool read_write) {
	if (file == NULL) {
		return -1;
	}
	return emulink_set_floppy(machine->pc->emulink, 0, file, read_write);
}

bool machine_floppy_busy(Machine* machine) {
	return emulink_floppy_busy(machine->pc->emulink, 0);
}

bool machine_floppy_dirty(Machine* machine) {
	return emulink_floppy_dirty(machine->pc->emulink, 0);
}

void machine_floppy_clean(Machine* machine) {
	emulink_floppy_clean(machine->pc->emulink, 0);
}

static int cdrom_read(void* context, uint32_t sector, uint8_t* data,
					  uint32_t count) {
	return exchange_disc_read(context, sector, data, count);
}

int machine_cdrom(Machine* machine, const char* path) {
	if (path != NULL && (path[0] == '\0' || strcmp(path, "-") == 0)) {
		path = NULL;
	}
	storage_lock();
	ExchangeDisc* disc = NULL;
	if (path != NULL) {
		struct stat details;
		if (storage_stat(path, &details) != 0) {
			storage_unlock();
			return -1;
		}
		if (S_ISDIR(details.st_mode)) {
			char error[512];
			disc = exchange_disc_open(path, error, sizeof(error));
			if (disc == NULL) {
				(void)fprintf(stderr, "%s\n", error);
				storage_unlock();
				return -1;
			}
		} else if (!S_ISREG(details.st_mode)) {
			storage_unlock();
			errno = EINVAL;
			return -1;
		}
	}
	IDEIFState* ide = machine->pc->ide2;
	const int result = disc != NULL
						   ? ide_change_cd_reader(ide, 0, cdrom_read, disc,
												  exchange_disc_sectors(disc))
						   : ide_change_cd(ide, 0, path);
	if (result != 0) {
		exchange_disc_close(disc);
		storage_unlock();
		errno = EIO;
		return -1;
	}
	exchange_disc_close(machine->cdrom);
	machine->cdrom = disc;
	storage_unlock();
	return 0;
}

PC* machine_pc(const Machine* machine) { return machine->pc; }

static unsigned int picture_register(VGAState* vga, unsigned int port,
									 unsigned int index) {
	unsigned int saved = vga_ioport_read(vga, port);
	vga_ioport_write(vga, port, index);
	unsigned int value = vga_ioport_read(vga, port + 1);
	vga_ioport_write(vga, port, saved);
	return value;
}

MachinePicture machine_picture(const Machine* machine) {
	VGAState* vga = machine->pc->vga;
	unsigned int port = vga_ioport_read(vga, 0x3cc) & 1 ? 0x3d4 : 0x3b4;
	unsigned int horizontal = picture_register(vga, port, 1) + 1;
	unsigned int overflow = picture_register(vga, port, 7);
	unsigned int vertical = picture_register(vga, port, 0x12) |
							((overflow & 2) << 7) | ((overflow & 0x40) << 3);
	unsigned int sequencer = picture_register(vga, 0x3c4, 1);
	unsigned int graphics = picture_register(vga, 0x3ce, 6) & 1;
	unsigned int width = horizontal * 8;
	if (graphics) {
		unsigned int shift = (picture_register(vga, 0x3ce, 5) >> 5) & 3;
		if (shift < 2 && (sequencer & 8)) {
			width *= 2;
		}
	} else {
		width = horizontal * ((sequencer & 1) || machine->force_8dm ? 8U : 9U);
		if (sequencer & 8) {
			width *= 2;
		}
	}
	int w = (int)width;
	int h = (int)vertical + 1;
	if (graphics) {
		w = w < machine->width ? w : machine->width;
		h = h < machine->height ? h : machine->height;
	} else if (w > machine->width || h > machine->height) {
		return (MachinePicture){.stride = machine->width};
	}
	return (MachinePicture){.x = (machine->width - w) / 2,
							.y = (machine->height - h) / 2,
							.width = w,
							.height = h,
							.stride = machine->width};
}

static int network_receive(void* context, const uint8_t* frame, size_t size,
						   uint64_t time_us) {
	(void)time_us;
	Machine* machine = context;
	return ne2000_input(machine->pc->ne2000, frame, (int)size) ? 0 : 1;
}

static void network_send(void* context, const uint8_t* frame, int size) {
	Machine* machine = context;
	guestnet_transmit(&machine->network, frame, (size_t)size,
					  machine_clock_us());
}

GuestNet* machine_network_port(Machine* machine, GuestNetFrame send,
							   void* context, const uint8_t base_mac[6]) {
	GuestNet* network = &machine->network;
	*network = (GuestNet){.send = send, .link = context, .guest = machine};
	guestnet_mac(base_mac, network->mac);
	network->receive = network_receive;
	ne2000_attach(machine->pc->ne2000, network->mac, machine, network_send);
	return network;
}
