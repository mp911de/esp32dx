#include "machine-internal.h"

static MachineCpu* active_cpu;

uint64_t cpu_clock(const MachineCpu* cpu) {
	return cpu->step_clock +
		   ((uint32_t)*cpu->timers.counter - cpu->timers.start);
}

static uint64_t read_clock(void* opaque) {
	const Machine* machine = opaque;
	const uint64_t clocks = cpu_clock(&machine->cpu);
	const uint64_t hz = machine->cpu.hz;
	return machine->cpu.time_base_ns + clocks / hz * 1000000000 +
		   clocks % hz * 1000000000 / hz;
}

static uint64_t deadline(const MachineCpu* cpu, uint64_t due) {
	if (due <= cpu->time_base_ns) {
		return 0;
	}
	const uint64_t ns = due - cpu->time_base_ns;
	const uint64_t hz = cpu->hz;
	return ns / 1000000000 * hz +
		   (ns % 1000000000 * hz + 999999999) / 1000000000;
}

static void update_cpu_clock_limit(MachineCpu* cpu) {
	uint64_t end = cpu->event_clock;
	uint64_t clocks = end > cpu->step_clock ? end - cpu->step_clock : 0;
	cpu->timers.limit = clocks < UINT32_MAX ? (uint32_t)clocks : UINT32_MAX;
}

static void timer_deadline_changed(void* opaque) {
	Machine* machine = opaque;
	GuestTimer* head = machine->cpu.timers.head;
	uint64_t end = head ? deadline(&machine->cpu, head->due) : UINT64_MAX;
	machine->cpu.event_clock = end;
	if (machine->cpu.step_end) {
		update_cpu_clock_limit(&machine->cpu);
		if (end < machine->cpu.step_end) {
			const uint64_t now = cpu_clock(&machine->cpu);
			machine->cpu.step_end = end;
			cpui386_reschedule(machine->pc->cpu,
							   end > now ? (int)(end - now) : 0);
		}
	}
}

int machine_guest_us(uint64_t* us) {
	if (active_cpu == NULL) {
		return 0;
	}
	*us = clock_now(&active_cpu->timers) / 1000;
	return 1;
}

int machine_guest_clock(uint64_t* clocks, uint64_t* hz) {
	if (active_cpu == NULL) {
		return 0;
	}
	*clocks = cpu_clock(active_cpu);
	*hz = active_cpu->hz;
	return 1;
}

void cpu_run_slice(void* argument) {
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
	if (machine->cpu.cycles >= machine->cpu.event_clock) {
		timer_dispatch(&machine->cpu.timers);
	}
	if (pc->enable_serial) {
		u8250_update(pc->serial);
	}
	kbd_step(pc->i8042);
	ne2000_step(pc->ne2000);
	machine->cpu.slice_end += machine->cpu.slice_clocks;
	machine->cpu.slice_end_fraction += machine->cpu.slice_remainder;
	if (machine->cpu.slice_end_fraction >= 1000000) {
		machine->cpu.slice_end++;
		machine->cpu.slice_end_fraction -= 1000000;
	}
	while (machine->cpu.cycles < machine->cpu.slice_end) {
		const uint64_t end = machine->cpu.event_clock < machine->cpu.slice_end
								 ? machine->cpu.event_clock
								 : machine->cpu.slice_end;
		machine->cpu.step_end = end;
		machine->cpu.step_clock = machine->cpu.cycles;
		machine->cpu.timers.start = (uint32_t)*machine->cpu.timers.counter;
		update_cpu_clock_limit(&machine->cpu);
		cpui386_step(pc->cpu, (int)(end - machine->cpu.cycles));
		machine->cpu.step_end = 0;
		if (cpui386_shutdown(pc->cpu)) {
			pc->reset_request = 1;
			break;
		}
		const uint32_t done =
			(uint32_t)*machine->cpu.timers.counter - machine->cpu.timers.start;
		machine->cpu.cycles = done ? machine->cpu.cycles + done : end;
		machine->cpu.step_clock = machine->cpu.cycles;
		machine->cpu.timers.start = (uint32_t)*machine->cpu.timers.counter;
		if (machine->cpu.cycles >= machine->cpu.event_clock) {
			timer_dispatch(&machine->cpu.timers);
		}
		machine_draw(machine);
	}
	sb16_dma_sync(pc->sb16);
}

enum { MACHINE_LAG_US = 10000 };

void cpu_wait_for_slice(Machine* machine, uint64_t sliced) {
	machine->cpu.slices++;
	const uint64_t due_us =
		machine->cpu.start_us + machine->cpu.slices * machine->cpu.slice_us;
	if (sliced > due_us + MACHINE_LAG_US) {
		machine->cpu.start_us += sliced - due_us - MACHINE_LAG_US;
	}
	machine_clock_wait(machine->cpu.start_us +
					   machine->cpu.slices * machine->cpu.slice_us);
}

void cpu_clock_reset(Machine* machine, uint64_t hz) {
	GuestClock* timers = &machine->cpu.timers;
	machine->cpu.time_base_ns = clock_now(timers);
	machine->cpu.hz = hz;
	const uint64_t slice = machine->cpu.hz * machine->cpu.slice_us;
	machine->cpu.slice_clocks = slice / 1000000;
	machine->cpu.slice_remainder = slice % 1000000;
	machine->cpu.cycles = machine->cpu.step_clock = machine->cpu.step_end = 0;
	machine->cpu.slice_end = machine->cpu.slice_end_fraction =
		machine->cpu.slices = 0;
	timers->opaque = machine;
	timers->sample = read_clock;
	timers->changed = timer_deadline_changed;
	timers->start = (uint32_t)*timers->counter;
	timer_deadline_changed(machine);
}

void cpu_clock_start(Machine* machine) {
	active_cpu = &machine->cpu;
	machine->cpu.start_us = machine_clock_us();
}
