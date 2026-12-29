#ifndef MACHINE_INTERNAL_H
#define MACHINE_INTERNAL_H
#include <stdatomic.h>

#include "exchange-disc.h"
#include "machine-core.h"

enum { AUDIO_CHANGES = 256 };
typedef struct {
	uint32_t frame;
	int level[2];
} AudioLevelChange;

typedef struct {
	uint64_t hz;
	uint64_t slice_clocks;
	uint32_t slice_us;
	uint64_t start_us;
	uint64_t slices;
	uint64_t cycles;
	uint64_t slice_end;
	uint32_t slice_remainder;
	uint32_t slice_end_fraction;
	uint64_t step_clock;
	GuestClock timers;
	uint64_t step_end;
	uint64_t event_clock;
	uint64_t time_base_ns;
#ifdef MACHINE_TIME_FROM_STEPS
	uint64_t rate_ns;
	uint64_t rate_clock;
#endif
	uint64_t wall_us;
	uint64_t lag_us;
	uint64_t lag_since_us;
	uint64_t nominal_hz;
	bool halted;
} MachineCpu;

typedef struct {
	int width;
	int height;
	bool redraw_pending;
	uint64_t drawn_us;
	MachinePicture offered;
	Framebuffer own_framebuffer;
	Framebuffer* framebuffer;
} MachineVideo;

typedef struct {
	uint64_t produced_frames;
	uint64_t missing_frames;
	uint32_t playback_frame;
	int speaker_input;
	int dac_input[2];
	int mixed_level[2];
	unsigned head;
	unsigned count;
	AudioLevelChange changes[AUDIO_CHANGES];
} MachineAudio;

typedef struct {
	int buttons;
	int control;
} MachinePs2;

typedef enum { POINTER_OFF, POINTER_READY, POINTER_ABSOLUTE } PointerMode;

typedef struct {
	bool placed;
	bool pressed;
	uint16_t x;
	uint16_t y;
	int dx;
	int dy;
	int dz;
	int buttons;
} PointerEvent;

enum { POINTER_EVENTS = 8 };

typedef struct {
	PointerMode mode;
	bool unread;
	bool placed;
	uint16_t x;
	uint16_t y;
	PointerEvent events[POINTER_EVENTS];
	unsigned count;
	int dx;
	int dy;
	int dz;
	int buttons;
	int nudge;
	uint64_t sent_us;
} MachinePointer;

enum { MACHINE_FAULTS = 8 };

typedef struct {
	CPUI386_Fault cpu;
	uint32_t times;
	uint32_t order;
	uint64_t first_us;
	uint64_t last_us;
} MachineFault;

typedef struct {
	atomic_uint changes;
	uint32_t order;
	MachineFault entries[MACHINE_FAULTS];
} MachineFaults;

typedef struct WindowsDisplay WindowsDisplay;

struct Machine {
	PC* pc;
	ExchangeDisc* cdrom;
	void (*cdrom_ejected)(void);
	int fill_cmos;
	GuestPort network;
	MachineBoot boot;
	int boot_order;
	bool floppy_inserted;
	bool hold_reset;
	MachineState state;
	MachineStop stop;
	const char* disk_error;
	MachineCpu cpu;
	MachineVideo video;
	MachineAudio audio;
	MachinePs2 ps2;
	MachinePointer pointer;
	WindowsDisplay* windows;
	MachineFaults faults;
};

uint64_t cpu_clock(const MachineCpu* cpu);
#ifndef MACHINE_TIME_FROM_STEPS
uint64_t cpu_elapsed_us(const MachineCpu* cpu);
bool cpu_is_far_behind(const MachineCpu* cpu);
void cpu_stood_still(MachineCpu* cpu, uint64_t since_us);
#endif
void cpu_clock_reset(Machine* machine, uint64_t hz);
void cpu_clock_start(Machine* machine);
void cpu_run_slice(void* argument);
void cpu_wait_for_slice(Machine* machine, uint64_t sliced);
void audio_attach(Machine* machine);
void audio_reset(Machine* machine);
void video_retrace(void* opaque);
void video_init(Machine* machine, const MachineConfig* config,
				uint16_t* pixels);
void faults_attach(Machine* machine);
void pointer_attach(Machine* machine);
void pointer_step(Machine* machine);
void windows_display_attach(Machine* machine);
void windows_display_reset(Machine* machine);
bool windows_display_shown(const Machine* machine);
bool windows_display_publish(Machine* machine);
void machine_disk_error(void* context, int writing);
int machine_disk(Machine* machine, const char* path);
#ifdef MACHINE_OPTICAL
void optical_drive_attach(IDEIFState* ide);
void optical_drive_update(IDEIFState* ide);
#endif
const char* cdrom_folder(const char* path);
#endif
