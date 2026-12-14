#ifndef ESP386DX_MACHINE_H
#define ESP386DX_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "framebuffer.h"
#include "guest-port.h"

typedef struct {
	uint8_t read_wait;
	uint8_t write_wait;
} MemoryWaits;

typedef struct {
	const char* name;
	uint64_t clock_hz;
	MemoryWaits memory;
	uint8_t video_wait;
} MachineSpeed;

typedef struct {
	const MachineSpeed* clock;
	const MemoryWaits* memory;
	const char* disk;
	bool fpu;
} MachineBoot;

typedef struct {
	struct {
		const char* bios;
		const char* vga_bios;
		const char* floppy;
		const char* cdrom;
		long mem_size;
		long vga_mem_size;
		int width;
		int height;
		int cpu_gen;
		bool fill_cmos;
	} hardware;
	MachineBoot boot;
	uint32_t slice_us;
	int boot_order;
	bool hold_reset;
	Framebuffer* framebuffer;
} MachineConfig;

typedef enum {
	MACHINE_RUNNING,
	MACHINE_STOPPED,
	MACHINE_OFF,
	MACHINE_RESET
} MachineState;

typedef struct {
	const char* reason;
	uint32_t cs;
	uint32_t ip;
} MachineStop;

typedef struct Machine Machine;
typedef void MachineRedraw(void* context, int x, int y, int width, int height);
struct TextScreen;

typedef struct {
	int x;
	int y;
	int width;
	int height;
	int stride;
} MachinePicture;

typedef struct {
	uint64_t clocks;
	uint64_t slice_us;
	uint64_t draw_us;
} MachineLoad;

const MachineSpeed* machine_speed(const char* name);
MachineLoad machine_load(const Machine* machine);
Machine* machine_new(const MachineConfig* config, MachineRedraw* redraw,
					 void* redraw_data, uint32_t* pixels);
const MachineSpeed* machine_clock(const Machine* machine);
MemoryWaits machine_waits(const Machine* machine);
MachineState machine_step(Machine* machine);
bool machine_redraw_pending(const Machine* machine);
bool machine_draw(Machine* machine);
void machine_draw_offload(Machine* machine);
bool machine_draw_offloaded(Machine* machine);
bool machine_capture_text(Machine* machine, struct TextScreen* screen);
void machine_finish_text_capture(Machine* machine, struct TextScreen* screen);
Framebuffer* machine_framebuffer(Machine* machine);
const MachineStop* machine_stop(const Machine* machine);
void machine_reset(Machine* machine);
int machine_boot(Machine* machine, MachineBoot boot);
enum { MACHINE_SOUND_RATE = 44100, MACHINE_SOUND_FRAMES = 128 };

uint64_t machine_missing_audio_frames(const Machine* machine);
void machine_sound(Machine* machine, int16_t* stereo, unsigned int frames);
bool machine_claim_guest_audio_block(Machine* machine);
bool machine_claim_audio_block(uint64_t* produced_frames, uint64_t elapsed_us);
void machine_key(Machine* machine, int down, int code);
unsigned machine_leds(const Machine* machine);
void machine_mouse(Machine* machine, int dx, int dy, int dz, int buttons);
int machine_floppy(Machine* machine, const char* path, bool read_write);
int machine_floppy_opened(Machine* machine, FILE* file, bool read_write);
bool machine_floppy_busy(Machine* machine);
bool machine_floppy_dirty(Machine* machine);
void machine_floppy_clean(Machine* machine);
int machine_cdrom(Machine* machine, const char* path);
MachinePicture machine_picture(const Machine* machine);
GuestPort* machine_network_port(Machine* machine, BridgeFrame send,
								void* context, const uint8_t base_mac[6]);

uint64_t machine_clock_us(void);
int machine_guest_us(uint64_t* us);
int machine_guest_clock(uint64_t* clocks, uint64_t* hz);
void machine_clock_wait(uint64_t due_us);
void machine_roms(const void* bios, size_t bios_size, const void* vga,
				  size_t vga_size);

#endif
