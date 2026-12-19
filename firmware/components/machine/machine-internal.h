#ifndef MACHINE_INTERNAL_H
#define MACHINE_INTERNAL_H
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

struct Machine {
	PC* pc;
	ExchangeDisc* cdrom;
	int fill_cmos;
	GuestPort network;
	MachineBoot boot;
	MemoryWaits waits;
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
};

uint64_t cpu_clock(const MachineCpu* cpu);
#ifndef I386_TIMING
uint64_t cpu_elapsed_us(const MachineCpu* cpu);
bool cpu_is_catching_up(const MachineCpu* cpu);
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
void machine_disk_error(void* context, int writing);
int machine_disk(Machine* machine, const char* path);
const char* cdrom_folder(const char* path);
#endif
