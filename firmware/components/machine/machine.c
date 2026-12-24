#include <stdlib.h>
#include <string.h>

#include "allocation.h"
#include "machine-internal.h"
#include "marks.h"
#include "storage-io.h"
#include "trace.h"

enum { PIT_CONTROL = 3, PIT_POST_BEEP_CHANNEL2 = 0xB6 };
enum {
	CMOS_BOOT_ORDER = 0x3d,
	CMOS_TEXT_ROWS = 0x50,
	BOOT_DISK_FIRST = 0x12,
	BOOT_FLOPPY_FIRST = 0x21
};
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
	uint16_t* pixels;
	const char* cdrom_folder;
} Construction;

static void ejected(void* context) {
	Machine* machine = context;
	exchange_disc_close(machine->cdrom);
	machine->cdrom = NULL;
	if (machine->cdrom_ejected) {
		machine->cdrom_ejected();
	}
}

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
		.retrace_data = machine,
		.sound = config->hardware.sound};
	machine->pc =
		pc_new(construction->redraw, construction->redraw_data,
			   (uint8_t*)construction->pixels, &pc, &machine->cpu.timers);
	pointer_attach(machine);
	windows_display_attach(machine);
	faults_attach(machine);
	ide_watch_disk_error(machine->pc->ide, machine_disk_error, machine);
	if (pc.disks[2] == NULL) {
		ide_attach_cd(machine->pc->ide2, 0, NULL);
	}
	machine->cdrom_ejected = config->hardware.cdrom_ejected;
	ide_watch_cd_eject(machine->pc->ide2, 0, ejected, machine);
#ifdef MACHINE_OPTICAL
	optical_drive_attach(machine->pc->ide2);
#endif
	if (construction->cdrom_folder != NULL &&
		machine_cdrom(machine, construction->cdrom_folder) != 0) {
		machine_core_abort();
	}
	machine->fill_cmos = config->hardware.fill_cmos;
	machine->boot_order = config->boot_order;
	cmos_set(machine->pc->cmos, CMOS_TEXT_ROWS, config->hardware.text_rows);
	machine->floppy_inserted = config->hardware.floppy != NULL;
	machine->boot = config->boot;
	if (machine->hold_reset) {
		machine->state = MACHINE_RESET;
	} else {
		machine_reset(machine);
	}
}

Machine* machine_new(const MachineConfig* config, MachineRedraw* redraw,
					 void* redraw_data, uint16_t* pixels) {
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
	marks_attach();
	return machine;
}

MachineState machine_step(Machine* machine) {
	if (machine->state != MACHINE_RUNNING) {
		return machine->state;
	}
#ifdef MACHINE_OPTICAL
	optical_drive_update(machine->pc->ide2);
#endif
	const bool aborted = machine_guard(cpu_run_slice, machine);
	const uint64_t sliced = machine_clock_us();
	if (aborted) {
		CPUI386_State state;
		cpui386_get_state(machine->pc->cpu, &state);
		const char* disk = machine->disk_error;
		machine->stop = (MachineStop){disk != NULL ? disk : "CPU core abort",
									  state.seg[1], state.ip, disk != NULL};
		windows_display_reset(machine);
		machine->state = MACHINE_STOPPED;
	} else {
		pointer_step(machine);
	}
	cpu_wait_for_slice(machine, sliced);
	if (machine->state == MACHINE_RUNNING) {
		machine_draw(machine);
		if (machine->pc->shutdown_state == 8) {
			windows_display_reset(machine);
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

uint64_t machine_clocks(const Machine* machine) { return machine->cpu.cycles; }

bool machine_halted(const Machine* machine) { return machine->cpu.halted; }

static void start_boot(void* argument) {
	Machine* machine = argument;
	MachineBoot boot = machine->boot;
	machine->state = MACHINE_RESET;
	if (!boot.clock) {
		boot.clock = &speeds[0];
	}
	machine->waits = boot.memory ? *boot.memory : boot.clock->memory;
	boot.memory = &machine->waits;
	machine->boot = boot;
	cpu_clock_reset(machine, boot.clock->clock_hz);
	audio_reset(machine);
	windows_display_reset(machine);
	PC* pc = machine->pc;
	const int floppy_or_disk =
		machine->floppy_inserted ? BOOT_FLOPPY_FIRST : BOOT_DISK_FIRST;
	cmos_set(
		pc->cmos, CMOS_BOOT_ORDER,
		(uint8_t)(machine->boot_order ? machine->boot_order : floppy_or_disk));
	i8254_ioport_write(pc->pit, PIT_CONTROL, PIT_POST_BEEP_CHANNEL2);
	pc_boot(pc, machine->cpu.hz, machine->waits.read_wait,
			machine->waits.write_wait, boot.fpu, machine->fill_cmos);
	cpui386_set_vram_wait(pc->cpu, boot.clock->video_wait);
	pc->boot_start_time = (uint32_t)(machine->cpu.time_base_ns / 1000);
	pc->reset_request = pc->shutdown_state = 0;
	machine->disk_error = NULL;
	machine->pointer = (MachinePointer){0};
	memset(pc->vga_mem, 0, pc->vga_mem_size);
	cpu_clock_start(machine);
	pc->full_update = 2;
	machine->video.redraw_pending = true;
	machine->state = MACHINE_RUNNING;
	trace_send(TRACE_BIOS_START, 0);
}

MachineBootResult machine_boot(Machine* machine, MachineBoot boot) {
	if (boot.disk != machine->boot.disk &&
		(!boot.disk || !machine->boot.disk ||
		 strcmp(boot.disk, machine->boot.disk)) &&
		machine_disk(machine, boot.disk) != 0) {
		return MACHINE_BOOT_DISK_ERROR;
	}
	machine->boot = boot;
	return machine_guard(start_boot, machine) ? MACHINE_BOOT_CORE_ERROR
											  : MACHINE_BOOT_OK;
}

void machine_reset(Machine* machine) { start_boot(machine); }

PC* machine_pc(const Machine* machine) { return machine->pc; }
