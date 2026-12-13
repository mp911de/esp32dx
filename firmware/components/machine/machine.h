#ifndef ESP386DX_MACHINE_H
#define ESP386DX_MACHINE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include "guestnet.h"
#include "pc.h"
#include "picture.h"

typedef struct {
	uint8_t read_wait;
	uint8_t write_wait;
} MemoryWaits;

typedef struct {
	const char* name;
	uint64_t clock_hz;
	MemoryWaits memory;
} MachineSpeed;

typedef struct {
	const MachineSpeed* clock;
	const MemoryWaits* memory;
	const char* disk;
	bool fpu;
} MachineBoot;

typedef struct {
	PCConfig pc;
	MachineBoot boot;
	uint32_t slice_us;
	int boot_order;
	bool hold_reset;
	Picture* picture;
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
struct TextScreen;
typedef void MachineGuarded(void* argument);

typedef struct {
	int x;
	int y;
	int width;
	int height;
	int stride;
} MachinePicture;

const MachineSpeed* machine_speed(const char* name);
Machine* machine_new(MachineConfig* config, SimpleFBDrawFunc* redraw,
					 void* redraw_data, uint32_t* pixels);
const MachineSpeed* machine_clock(const Machine* machine);
MemoryWaits machine_waits(const Machine* machine);
MachineState machine_step(Machine* machine);
bool machine_picture_due(const Machine* machine);
bool machine_draw(Machine* machine);
bool machine_text(Machine* machine, struct TextScreen* screen);
bool machine_text_take(Machine* machine, _Atomic(struct TextScreen*)* request);
Picture* machine_picture_source(Machine* machine);
const MachineStop* machine_stop(const Machine* machine);
void machine_reset(Machine* machine);
int machine_boot(Machine* machine, MachineBoot boot);
enum { MACHINE_SOUND_RATE = 44100, MACHINE_SOUND_FRAMES = 128 };

uint64_t machine_sound_shortfall(const Machine* machine);
void machine_sound(Machine* machine, int16_t* stereo, unsigned int frames);
bool machine_audio_due(Machine* machine);
bool machine_sound_due(uint64_t* produced, uint64_t elapsed_us);
void machine_speaker_write(void* speaker, uint32_t value);
void machine_key(Machine* machine, int down, int code);
unsigned machine_leds(const Machine* machine);
void machine_mouse(Machine* machine, int dx, int dy, int dz, int buttons);
int machine_floppy(Machine* machine, const char* path, bool read_write);
int machine_floppy_opened(Machine* machine, FILE* file, bool read_write);
bool machine_floppy_busy(Machine* machine);
bool machine_floppy_dirty(Machine* machine);
void machine_floppy_clean(Machine* machine);
int machine_cdrom(Machine* machine, const char* path);
PC* machine_pc(const Machine* machine);
MachinePicture machine_picture(const Machine* machine);
GuestNet* machine_network_port(Machine* machine, GuestNetFrame send,
							   void* context, const uint8_t base_mac[6]);
int machine_guard(MachineGuarded* run, void* argument);

uint64_t machine_clock_us(void);
int machine_guest_us(uint64_t* us);
int machine_guest_clock(uint64_t* clocks, uint64_t* hz);
void machine_clock_wait(uint64_t due_us);
void machine_roms(const void* bios, size_t bios_size, const void* vga,
				  size_t vga_size);

#endif
