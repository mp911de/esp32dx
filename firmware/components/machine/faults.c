#include <inttypes.h>
#include <string.h>

#include "machine-internal.h"

enum { LINE = 128, READ_ATTEMPTS = 100 };

static void keep(MachineFaults* faults, const CPUI386_Fault* fault) {
	const uint64_t now_us = machine_clock_us();
	MachineFault* place = &faults->entries[0];
	bool again = false;
	for (unsigned i = 0; i < MACHINE_FAULTS && !again; i++) {
		MachineFault* entry = &faults->entries[i];
		again = entry->times != 0 && entry->cpu.no == fault->no &&
				entry->cpu.ip == fault->ip &&
				entry->cpu.seg[1].sel == fault->seg[1].sel;
		if (again || entry->order < place->order) {
			place = entry;
		}
	}
	*place = (MachineFault){.cpu = *fault,
							.times = again ? place->times + 1 : 1,
							.order = ++faults->order,
							.first_us = again ? place->first_us : now_us,
							.last_us = now_us};
}

static void record(void* context, const CPUI386_Fault* fault) {
	MachineFaults* faults = &((Machine*)context)->faults;
	atomic_fetch_add(&faults->changes, 1);
	keep(faults, fault);
	atomic_fetch_add(&faults->changes, 1);
}

void faults_attach(Machine* machine) {
	cpui386_watch_faults(machine->pc->cpu, record, machine);
}

static bool find_next(MachineFaults* faults, uint32_t after,
					  MachineFault* found) {
	for (int attempt = 0; attempt < READ_ATTEMPTS; attempt++) {
		const unsigned before = atomic_load(&faults->changes);
		found->order = 0;
		for (unsigned i = 0; i < MACHINE_FAULTS; i++) {
			const MachineFault* entry = &faults->entries[i];
			if (entry->order > after &&
				(found->order == 0 || entry->order < found->order)) {
				*found = *entry;
			}
		}
		if (before % 2 == 0 && atomic_load(&faults->changes) == before) {
			return found->order != 0;
		}
	}
	return false;
}

static void write_fault(const MachineFault* fault, MachineLine* write,
						void* context) {
	static const char* const names[] = {"ES", "CS", "SS", "DS", "FS", "GS"};
	const CPUI386_Fault* cpu = &fault->cpu;
	char line[LINE];
	(void)snprintf(line, sizeof(line),
				   "Fault %d error %04" PRIX32 " at %04" PRIX32 ":%08" PRIX32
				   ", %" PRIu32 " times, first at %" PRIu64
				   " ms, last at %" PRIu64 " ms",
				   cpu->no, cpu->error, cpu->seg[1].sel, cpu->ip, fault->times,
				   fault->first_us / 1000, fault->last_us / 1000);
	write(context, line);
	const uint32_t* r = cpu->gpr;
	(void)snprintf(line, sizeof(line),
				   "  AX %08" PRIX32 " BX %08" PRIX32 " CX %08" PRIX32
				   " DX %08" PRIX32 " flags %08" PRIX32,
				   r[0], r[3], r[1], r[2], cpu->flags);
	write(context, line);
	(void)snprintf(line, sizeof(line),
				   "  SI %08" PRIX32 " DI %08" PRIX32 " BP %08" PRIX32
				   " SP %08" PRIX32,
				   r[6], r[7], r[5], r[4]);
	write(context, line);
	for (int i = 0; i < 6; i++) {
		(void)snprintf(line, sizeof(line),
					   "  %s %04" PRIX32 " base %08" PRIX32 " limit %08" PRIX32
					   " flags %04" PRIX32 " table %08" PRIX32 " %08" PRIX32,
					   names[i], cpu->seg[i].sel, cpu->seg[i].base,
					   cpu->seg[i].limit, cpu->seg[i].flags,
					   cpu->seg[i].table[1], cpu->seg[i].table[0]);
		write(context, line);
	}
	int used = snprintf(line, sizeof(line), "  code");
	for (int i = 0; i < cpu->code_size; i++) {
		used += snprintf(line + used, sizeof(line) - (size_t)used, " %02X",
						 cpu->code[i]);
	}
	used += snprintf(line + used, sizeof(line) - (size_t)used, ", stack");
	for (int i = 0; i < cpu->stack_size; i++) {
		used += snprintf(line + used, sizeof(line) - (size_t)used, " %04X",
						 cpu->stack[i]);
	}
	write(context, line);
}

void machine_faults(Machine* machine, MachineLine* write, void* context) {
	MachineFault fault = {0};
	unsigned written = 0;
	while (written < MACHINE_FAULTS &&
		   find_next(&machine->faults, fault.order, &fault)) {
		write_fault(&fault, write, context);
		written++;
	}
	if (written == 0) {
		write(context, "No fault recorded.");
	}
}
