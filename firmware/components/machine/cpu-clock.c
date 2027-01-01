#include "machine-internal.h"

#ifdef ESP_PLATFORM
#include "sdkconfig.h"
#endif

static MachineCpu* active_cpu;

uint64_t cpu_clock(const MachineCpu* cpu) {
	return cpu->step_clock +
		   ((uint32_t)*cpu->timers.counter - cpu->timers.start);
}

#ifndef MACHINE_TIME_FROM_STEPS
enum { CATCH_UP_DIVISOR = 8, DRAWING_LAG_US = 40000 };

static uint64_t lag_at(const MachineCpu* cpu, uint64_t now_us) {
	const uint64_t caught_up = (now_us - cpu->lag_since_us) / CATCH_UP_DIVISOR;
	return cpu->lag_us > caught_up ? cpu->lag_us - caught_up : 0;
}

uint64_t cpu_elapsed_us(const MachineCpu* cpu) {
	const uint64_t now_us = machine_clock_us();
	return now_us - cpu->wall_us - lag_at(cpu, now_us);
}

bool cpu_is_far_behind(const MachineCpu* cpu) {
	return lag_at(cpu, machine_clock_us()) > DRAWING_LAG_US;
}

void cpu_stood_still(MachineCpu* cpu, uint64_t since_us) {
	const uint64_t now_us = machine_clock_us();
	cpu->lag_us = lag_at(cpu, since_us) + now_us - since_us;
	cpu->lag_since_us = now_us;
}
#endif

static uint64_t read_clock(void* opaque) {
	const Machine* machine = opaque;
	const uint64_t clocks = cpu_clock(&machine->cpu);
	const uint64_t hz = machine->cpu.hz;
#ifdef MACHINE_TIME_FROM_STEPS
	const uint64_t ran = clocks - machine->cpu.rate_clock;
	return machine->cpu.time_base_ns + machine->cpu.rate_ns +
		   ran / hz * 1000000000 + ran % hz * 1000000000 / hz;
#else
	(void)clocks;
	(void)hz;
	return machine->cpu.time_base_ns + cpu_elapsed_us(&machine->cpu) * 1000;
#endif
}

static uint64_t deadline(const MachineCpu* cpu, uint64_t due) {
#ifdef MACHINE_TIME_FROM_STEPS
	const uint64_t base = cpu->time_base_ns + cpu->rate_ns;
	const uint64_t clocks = cpu->rate_clock;
#else
	const uint64_t base = cpu->time_base_ns + cpu_elapsed_us(cpu) * 1000;
	const uint64_t clocks = cpu_clock(cpu);
#endif
	if (due <= base) {
		return clocks;
	}
	const uint64_t ns = due - base;
	const uint64_t hz = cpu->hz;
	return clocks + ns / 1000000000 * hz +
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

static uint32_t ticks_per_ms(uint64_t hz) {
#ifdef MACHINE_TIME_FROM_STEPS
	return (uint32_t)(hz / 1000);
#else
	(void)hz;
#ifdef ESP_PLATFORM
	return CONFIG_ESP_DEFAULT_CPU_FREQ_MHZ * 1000U / (CATCH_UP_DIVISOR + 1) *
		   CATCH_UP_DIVISOR;
#else
	return 0;
#endif
#endif
}

static void set_slice_clocks(MachineCpu* cpu, uint64_t hz) {
	cpu->hz = hz;
	cpu->timers.ticks_per_ms = ticks_per_ms(hz);
	const uint64_t slice = hz * cpu->slice_us;
	cpu->slice_clocks = slice / 1000000;
	cpu->slice_remainder = slice % 1000000;
}

#ifndef MACHINE_TIME_FROM_STEPS
enum { SLOWEST_CPU_DIVISOR = 64 };

static void follow_cpu_speed(MachineCpu* cpu, uint64_t clocks, uint64_t us) {
	if (clocks == 0 || us == 0) {
		return;
	}
	const uint64_t slowest = cpu->nominal_hz / SLOWEST_CPU_DIVISOR;
	uint64_t hz = clocks * 1000000 / us;
	hz = hz < cpu->hz * 2 ? hz : cpu->hz * 2;
	hz = hz < cpu->nominal_hz ? hz : cpu->nominal_hz;
	set_slice_clocks(cpu, hz > slowest ? hz : slowest);
}
#endif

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
			windows_display_reset(machine);
			machine->state = MACHINE_RESET;
			return;
		}
		machine_reset(machine);
	}
#ifndef MACHINE_TIME_FROM_STEPS
	uint64_t ran_clocks = 0;
	uint64_t ran_us = 0;
	timer_deadline_changed(machine);
#endif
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
		clock_release(&machine->cpu.timers);
		update_cpu_clock_limit(&machine->cpu);
#ifndef MACHINE_TIME_FROM_STEPS
		const uint64_t began_us = machine_clock_us();
#endif
		cpui386_step(pc->cpu, (int)(end - machine->cpu.cycles));
		machine->cpu.step_end = 0;
		if (cpui386_shutdown(pc->cpu)) {
			pc->reset_request = 1;
			break;
		}
		const uint32_t done =
			(uint32_t)*machine->cpu.timers.counter - machine->cpu.timers.start;
		machine->cpu.cycles = done ? machine->cpu.cycles + done : end;
		machine->cpu.halted = done == 0;
#ifndef MACHINE_TIME_FROM_STEPS
		if (done != 0) {
			ran_clocks += done;
			ran_us += machine_clock_us() - began_us;
		}
#endif
		machine->cpu.step_clock = machine->cpu.cycles;
		machine->cpu.timers.start = (uint32_t)*machine->cpu.timers.counter;
		if (machine->cpu.cycles >= machine->cpu.event_clock) {
			timer_dispatch(&machine->cpu.timers);
		}
		machine_draw(machine);
	}
	sb16_dma_sync(pc->sb16);
#ifndef MACHINE_TIME_FROM_STEPS
	follow_cpu_speed(&machine->cpu, ran_clocks, ran_us);
#endif
}

enum { MACHINE_LAG_US = 10000, HALT_WAIT_US = 1000 };

void cpu_wait_for_slice(Machine* machine, uint64_t sliced) {
	machine->cpu.slices++;
#ifdef MACHINE_TIME_FROM_STEPS
	const uint64_t due_us =
		machine->cpu.start_us + machine->cpu.slices * machine->cpu.slice_us;
	if (sliced > due_us + MACHINE_LAG_US) {
		machine->cpu.start_us += sliced - due_us - MACHINE_LAG_US;
	}
	machine_clock_wait(machine->cpu.start_us +
					   machine->cpu.slices * machine->cpu.slice_us);
#else
	(void)sliced;
	const GuestTimer* next = machine->cpu.timers.head;
	if (machine->cpu.halted &&
		(next == NULL || next->due >= clock_now(&machine->cpu.timers) +
										  HALT_WAIT_US * 1000ULL)) {
		machine_clock_wait(machine_clock_us() + HALT_WAIT_US);
	}
#endif
}

void cpu_clock_reset(Machine* machine, uint64_t hz) {
	GuestClock* timers = &machine->cpu.timers;
	machine->cpu.time_base_ns = clock_now(timers);
	machine->cpu.wall_us = machine_clock_us();
	machine->cpu.lag_us = 0;
	machine->cpu.halted = false;
	machine->cpu.nominal_hz = hz;
	set_slice_clocks(&machine->cpu, hz);
	machine->cpu.cycles = machine->cpu.step_clock = machine->cpu.step_end = 0;
#ifdef MACHINE_TIME_FROM_STEPS
	machine->cpu.rate_ns = machine->cpu.rate_clock = 0;
#endif
	machine->cpu.slice_end = machine->cpu.slice_end_fraction =
		machine->cpu.slices = 0;
	timers->opaque = machine;
	timers->sample = read_clock;
	timers->changed = timer_deadline_changed;
	timers->start = (uint32_t)*timers->counter;
	timer_deadline_changed(machine);
}

#ifdef MACHINE_TIME_FROM_STEPS
void machine_set_rate(Machine* machine, uint64_t hz) {
	MachineCpu* cpu = &machine->cpu;
	cpu->rate_ns = clock_now(&cpu->timers) - cpu->time_base_ns;
	cpu->rate_clock = cpu_clock(cpu);
	cpu->nominal_hz = hz;
	set_slice_clocks(cpu, hz);
	timer_deadline_changed(machine);
}
#endif

void cpu_clock_start(Machine* machine) {
	active_cpu = &machine->cpu;
	machine->cpu.start_us = machine_clock_us();
}
