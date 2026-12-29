#ifndef ESP386DX_MACHINE_H
#define ESP386DX_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "framebuffer.h"
#include "guest-port.h"

typedef struct {
	const char* name;
	uint64_t clock_hz;
} MachineSpeed;

typedef struct {
	const MachineSpeed* clock;
	const char* disk;
	bool fpu;
} MachineBoot;

typedef enum {
	MACHINE_BOOT_OK = 0,
	MACHINE_BOOT_DISK_ERROR = -1,
	MACHINE_BOOT_CORE_ERROR = -2
} MachineBootResult;

typedef struct {
	struct {
		const char* bios;
		const char* vga_bios;
		const char* floppy;
		const char* cdrom;
		void (*cdrom_ejected)(void);
		long mem_size;
		long vga_mem_size;
		int width;
		int height;
		uint8_t text_rows;
		int cpu_gen;
		bool fill_cmos;
		int sound;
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
	bool disk;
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
	bool graphics;
} MachinePicture;

const MachineSpeed* machine_speed(const char* name);
uint64_t machine_clocks(const Machine* machine);
Machine* machine_new(const MachineConfig* config, MachineRedraw* redraw,
					 void* redraw_data, uint16_t* pixels);
const MachineSpeed* machine_clock(const Machine* machine);
MachineState machine_step(Machine* machine);
bool machine_redraw_pending(const Machine* machine);
bool machine_draw(Machine* machine);
void machine_capture_text(Machine* machine, struct TextScreen* screen);
Framebuffer* machine_framebuffer(Machine* machine);
const MachineStop* machine_stop(const Machine* machine);
typedef void MachineLine(void* context, const char* line);
void machine_faults(Machine* machine, MachineLine* write, void* context);
void machine_reset(Machine* machine);
#ifdef MACHINE_TIME_FROM_STEPS
void machine_set_rate(Machine* machine, uint64_t hz);
#endif
MachineBootResult machine_boot(Machine* machine, MachineBoot boot);
int machine_sound_card(void);
enum { MACHINE_SOUND_FRAMES = 128 };

uint64_t machine_missing_audio_frames(const Machine* machine);
void machine_mix_audio(Machine* machine, int16_t* stereo, unsigned int frames);
void machine_mix_synthesizers(const Machine* machine, int16_t* stereo,
							  unsigned int frames);
bool machine_claim_guest_audio_block(Machine* machine);
bool machine_claim_audio_block(uint64_t* produced_frames, uint64_t elapsed_us);
void machine_key(Machine* machine, int down, int code);
unsigned machine_leds(const Machine* machine);
void machine_mouse(Machine* machine, int dx, int dy, int dz, int buttons);
bool machine_takes_points(const Machine* machine);
bool machine_mouse_ready(const Machine* machine);
void machine_point(Machine* machine, uint16_t x, uint16_t y);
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
bool machine_reserve_ram(size_t bytes);
void machine_release_unused_ram(void);
void machine_rom_reader(bool (*read_rom)(const char* file, void* destination,
										 size_t length),
						size_t bios_size, size_t vga_size);
void machine_roms(const void* bios, size_t bios_size, const void* vga,
				  size_t vga_size);
enum { MACHINE_BANNER_CELLS = 80 };
void machine_rom_banner(const uint16_t* cells, size_t count);

#endif
