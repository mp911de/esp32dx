#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "allocation.h"
#include "machine-internal.h"
#include "storage-io.h"

enum { PIT_CONTROL = 3, PIT_POST_BEEP_CHANNEL2 = 0xB6 };
#define MHZ(mhz, read, write) \
	{#mhz "mhz", (mhz) * 1000000ULL, {read, write}, ((mhz) * 3 + 7) / 8 - 2}

static const MachineSpeed speeds[] = {{"default", 58000000ULL, {0, 0}, 0},
#ifdef I386_TIMING
									  MHZ(16, 0, 1),
									  MHZ(25, 0, 0),
									  MHZ(33, 0, 0),
									  MHZ(40, 0, 1)
#endif
};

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
	const MachineConfig* config;
	MachineRedraw* redraw;
	void* redraw_data;
	uint32_t* pixels;
	const char* cdrom_folder;
} Construction;

static void construct(void* argument) {
	machine_allocations_begin();
	Construction* construction = argument;
	Machine* machine = construction->machine;
	const MachineConfig* config = construction->config;
	PCConfig pc = {
		.bios = config->hardware.bios,
		.vga_bios = config->hardware.vga_bios,
		.mem_size = config->hardware.mem_size,
		.vga_mem_size = config->hardware.vga_mem_size,
		.width = config->hardware.width,
		.height = config->hardware.height,
		.cpu_gen = config->hardware.cpu_gen,
		.fill_cmos = config->hardware.fill_cmos,
		.disks = {[0] = config->boot.disk,
				  [2] = construction->cdrom_folder ? NULL
												   : config->hardware.cdrom},
		.iscd = {[2] = config->hardware.cdrom != NULL},
		.fdd = {config->hardware.floppy},
		.retrace = video_retrace,
		.retrace_data = machine};
	machine->pc =
		pc_new(construction->redraw, construction->redraw_data,
			   (uint8_t*)construction->pixels, &pc, &machine->cpu.timers);
	if (pc.disks[2] == NULL) {
		ide_attach_cd(machine->pc->ide2, 0, NULL);
	}
	if (construction->cdrom_folder != NULL &&
		machine_cdrom(machine, construction->cdrom_folder) != 0) {
		machine_core_abort();
	}
	machine->fill_cmos = config->hardware.fill_cmos;
	machine->boot_order = config->boot_order;
	machine->boot = config->boot;
	if (machine->hold_reset) {
		machine->state = MACHINE_RESET;
	} else {
		machine_reset(machine);
	}
}

Machine* machine_new(const MachineConfig* config, MachineRedraw* redraw,
					 void* redraw_data, uint32_t* pixels) {
	Machine* machine = calloc(1, sizeof(*machine));
	if (!machine) {
		return NULL;
	}
	machine->cpu.slice_us =
		config->slice_us ? config->slice_us : MACHINE_SLICE_US;
	machine->hold_reset = config->hold_reset;
	const char* folder = cdrom_folder(config->hardware.cdrom);
	Construction construction = {machine,     config, redraw,
								 redraw_data, pixels, folder};
	void* checkpoint = storage_startup_checkpoint();
	machine->cpu.timers.now = (uint64_t)get_uticks() * 1000;
	if (machine_guard(construct, &construction)) {
		exchange_disc_close(machine->cdrom);
		storage_startup_rollback(checkpoint);
		machine_allocations_rollback();
		free(machine);
		return NULL;
	}
	machine_allocations_commit();
	video_init(machine, config, pixels);
	audio_attach(machine);
	return machine;
}

uint64_t profile_wait_us, profile_waits, profile_slices;
typedef struct {
	uint32_t cs;
	uint32_t ip;
	uint32_t count;
	uint8_t real;
	uint8_t code[8];
} ProfileSpot;
enum { PROFILE_SPOTS = 1024, PROFILE_NEXT_IP_WORD = 9 };
static ProfileSpot profile_spots[PROFILE_SPOTS];
static uint32_t profile_other;

static const uint8_t* profile_at(Machine* machine, const CPUI386_State* state,
								 uint32_t linear, uint32_t size) {
	const uint8_t* memory = (const uint8_t*)machine->pc->phys_mem;
	const uint32_t limit = (uint32_t)machine->pc->phys_mem_size;
	uint32_t physical = linear;
	if (state->cr0 & 0x80000000U) {
		const uint32_t directory = (state->cr3 & ~0xfffU) + (linear >> 22) * 4;
		if (directory + 4 > limit) {
			return NULL;
		}
		uint32_t entry = 0;
		memcpy(&entry, memory + directory, 4);
		if (!(entry & 1)) {
			return NULL;
		}
		const uint32_t table = (entry & ~0xfffU) + ((linear >> 12) & 0x3ff) * 4;
		if (table + 4 > limit) {
			return NULL;
		}
		memcpy(&entry, memory + table, 4);
		if (!(entry & 1)) {
			return NULL;
		}
		physical = (entry & ~0xfffU) | (linear & 0xfff);
	}
	return physical + size <= limit ? memory + physical : NULL;
}

static void profile_sample(Machine* machine) {
	CPUI386_State state;
	cpui386_get_state(machine->pc->cpu, &state);
	state.ip = ((const uint32_t*)machine->pc->cpu)[PROFILE_NEXT_IP_WORD];
	profile_slices++;
	const uint32_t cs = state.seg[1] & 0xffff;
	uint32_t at = (cs * 31 + state.ip) & (PROFILE_SPOTS - 1);
	for (int probe = 0; probe < 16; probe++) {
		ProfileSpot* spot = &profile_spots[(at + probe) & (PROFILE_SPOTS - 1)];
		if (spot->count != 0 && spot->cs == cs && spot->ip == state.ip) {
			spot->count++;
			return;
		}
		if (spot->count == 0) {
			spot->cs = cs;
			spot->ip = state.ip;
			spot->count = 1;
			spot->real = !(state.cr0 & 1) || (state.flags & 0x20000);
			uint32_t base = cs << 4;
			if (!spot->real) {
				const uint8_t* descriptor =
					(cs & 4) ? NULL
							 : profile_at(machine, &state,
										  state.gdt_base + (cs & ~7U), 8);
				base = descriptor == NULL ? 0xffffffffU
										  : descriptor[2] | descriptor[3] << 8 |
												descriptor[4] << 16 |
												(uint32_t)descriptor[7] << 24;
			}
			const uint8_t* code =
				base == 0xffffffffU
					? NULL
					: profile_at(machine, &state, base + state.ip, 8);
			if (code != NULL) {
				memcpy(spot->code, code, 8);
			}
			return;
		}
	}
	profile_other++;
}

void profile_report(void) {
	for (int rank = 0; rank < 6; rank++) {
		ProfileSpot* best = NULL;
		for (int i = 0; i < PROFILE_SPOTS; i++) {
			if (profile_spots[i].count != 0 &&
				(best == NULL || profile_spots[i].count > best->count)) {
				best = &profile_spots[i];
			}
		}
		if (best == NULL || best->count == 0) {
			break;
		}
		const uint8_t* c = best->code;
		printf(
			"PROF spot %04lx:%08lx %s n=%lu %02x %02x %02x %02x %02x %02x %02x "
			"%02x\n",
			(unsigned long)best->cs, (unsigned long)best->ip,
			best->real ? "rm" : "pm", (unsigned long)best->count, c[0], c[1],
			c[2], c[3], c[4], c[5], c[6], c[7]);
		best->count = 0;
	}
	memset(profile_spots, 0, sizeof(profile_spots));
	if (profile_other) {
		printf("PROF spot other n=%lu\n", (unsigned long)profile_other);
	}
	profile_other = 0;
}

MachineState machine_step(Machine* machine) {
	if (machine->state != MACHINE_RUNNING) {
		return machine->state;
	}
	const uint64_t began = machine_clock_us();
	const bool aborted = machine_guard(cpu_run_slice, machine);
	const uint64_t sliced = machine_clock_us();
	machine->load.slice_us += sliced - began;
	profile_sample(machine);
	if (aborted) {
		CPUI386_State state;
		cpui386_get_state(machine->pc->cpu, &state);
		machine->stop = (MachineStop){"CPU core abort", state.seg[1], state.ip};
		machine->state = MACHINE_STOPPED;
	} else {
		ps2_mouse_event(machine->pc->mouse, 0, 0, 0, machine->ps2.buttons);
	}
	cpu_wait_for_slice(machine, sliced);
	if (machine->state == MACHINE_RUNNING) {
		machine_draw(machine);
		if (machine->pc->shutdown_state == 8) {
			machine->state = MACHINE_OFF;
		}
	}
	return machine->state;
}

const MachineStop* machine_stop(const Machine* machine) {
	return machine->state == MACHINE_STOPPED ? &machine->stop : NULL;
}

const MachineSpeed* machine_clock(const Machine* machine) {
	return machine->boot.clock;
}

MemoryWaits machine_waits(const Machine* machine) { return machine->waits; }

MachineLoad machine_load(const Machine* machine) {
	MachineLoad load = machine->load;
	load.clocks = machine->cpu.cycles;
	return load;
}

int machine_boot(Machine* machine, MachineBoot boot) {
	if (boot.disk != machine->boot.disk &&
		(!boot.disk || !machine->boot.disk ||
		 strcmp(boot.disk, machine->boot.disk)) &&
		machine_disk(machine, boot.disk) != 0) {
		return -1;
	}
	if (!boot.clock) {
		boot.clock = &speeds[0];
	}
	machine->waits = boot.memory ? *boot.memory : boot.clock->memory;
	boot.memory = &machine->waits;
	machine->boot = boot;
	cpu_clock_reset(machine, boot.clock->clock_hz);
	audio_reset(machine);
	PC* pc = machine->pc;
	if (machine->boot_order) {
		cmos_set(pc->cmos, 0x3d, (uint8_t)machine->boot_order);
	}
	i8254_ioport_write(pc->pit, PIT_CONTROL, PIT_POST_BEEP_CHANNEL2);
	pc_boot(pc, machine->cpu.hz, machine->waits.read_wait,
			machine->waits.write_wait, boot.fpu, machine->fill_cmos);
	cpui386_set_vram_wait(pc->cpu, boot.clock->video_wait);
	pc->boot_start_time = (uint32_t)(machine->cpu.time_base_ns / 1000);
	pc->reset_request = pc->shutdown_state = 0;
	memset(pc->vga_mem, 0, pc->vga_mem_size);
	cpu_clock_start(machine);
	if (machine->hold_reset) {
		pc->full_update = 2;
		machine->video.redraw_pending = true;
	}
	machine->state = MACHINE_RUNNING;
	return 0;
}

void machine_reset(Machine* machine) {
	(void)machine_boot(machine, machine->boot);
}

PC* machine_pc(const Machine* machine) { return machine->pc; }
