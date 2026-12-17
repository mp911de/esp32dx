#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

enum { START = 0x1000, TARGET = 0x2000, HANDLER = 0x3000, STACK = 0x8000 };

static const MemoryWaits zero_wait = {0, 0};

typedef struct {
	const char* name;
	uint8_t code[7];
	unsigned clocks[2];
	unsigned resume;
} Row;

static void irq0(void* opaque) {
	PC* pc = opaque;
	i8259_set_irq(pc->pic, 0, 1);
	i8259_set_irq(pc->pic, 0, 0);
}

static void prepare(PC* pc, int pm) {
	char* ram = pc->phys_mem;
	if (pm) {
		const uint64_t gdt[] = {0, 0x00cf9a000000ffff, 0x00cf92000000ffff};
		const uint8_t gdtr[] = {sizeof(gdt) - 1, 0, 0, 5, 0, 0};
		const uint8_t lgdt[] = {0x0f, 1, 0x15, 0, 6, 0, 0};
		memcpy(ram + 0x500, gdt, sizeof(gdt));
		memcpy(ram + 0x600, gdtr, sizeof(gdtr));
		memcpy(ram + START - sizeof(lgdt), lgdt, sizeof(lgdt));
		cpui386_reset_pm(pc->cpu, START - sizeof(lgdt));
		const uint64_t gate = 0x8e0000080000;
		memcpy(ram, &(uint64_t){gate | TARGET}, 8);
		memcpy(ram + 8 * 8, &(uint64_t){gate | HANDLER}, 8);
		const uint32_t frame[] = {TARGET, 8, 0x202};
		memcpy(ram + STACK, frame, sizeof(frame));
	} else {
		const uint8_t jump[] = {0xea, 0, START >> 8, 0, 0};
		memcpy(ram + 0xffff0, jump, sizeof(jump));
		memcpy(ram, &(uint32_t){TARGET}, 4);
		memcpy(ram + 8 * 4, &(uint32_t){HANDLER}, 4);
		const uint16_t frame[] = {TARGET, 0, 0x202};
		memcpy(ram + STACK, frame, sizeof(frame));
	}
	cpui386_step(pc->cpu, 1);
	cpui386_set_gpr(pc->cpu, 1, 4);
	cpui386_set_gpr(pc->cpu, 2, 0x80);
	cpui386_set_gpr(pc->cpu, 4, STACK);
	cpui386_set_gpr(pc->cpu, 6, 0x4000);
	cpui386_set_gpr(pc->cpu, 7, 0x5000);
	cpu_setflags(pc->cpu, 0x200, 0);
	i8259_ioport_write(pc->pic, 0x20, 0x13);
	i8259_ioport_write(pc->pic, 0x21, 8);
	i8259_ioport_write(pc->pic, 0x21, 1);
	i8259_ioport_write(pc->pic, 0x21, 0xfe);
}

static int check(Machine* machine, const Row* row, int pm) {
	MachineBoot boot = {.clock = machine_speed("16mhz"), .memory = &zero_wait};
	if (machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	const uint64_t epoch = clock_now(pc->clock);
	prepare(pc, pm);
	char* ram = pc->phys_mem;
	memset(ram + START, 0x90, 64);
	memset(ram + TARGET, 0x90, 64);
	memcpy(ram + START, row->code, sizeof(row->code));
	if (pm && row->code[0] == 0x9a) {
		ram[START + 5] = 8;
	}
	const int fault = row->code[0] == 0xf6;
	if (fault) {
		ram[TARGET] = (char)0xcf;
	}
	ram[HANDLER] = (char)0xf4;
	const long start = *pc->clock->counter;
	const long entry = pm ? 59 : 37;
	const long bound = row->clocks[pm];
	const long due = bound - 2;
	GuestTimer timer;
	timer_init(&timer, pc->clock, irq0, pc);
	timer_mod(&timer, epoch + due * 1000 / 16);
	const MachineState state = machine_step(machine);
	timer_del(&timer);
	if (state != MACHINE_RUNNING) {
		return 1;
	}
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	uint32_t resume = 0;
	memcpy(&resume, ram + cpu.gpr[4], pm ? 4 : 2);
	const long first = *pc->clock->counter - start - due - 5;
	const long wait = first - entry;
	const long masked = fault ? (pm ? 38 : 22) : 0;
	int failed = cpu.ip != HANDLER || wait > bound || resume != row->resume ||
				 wait != 2 + masked;
	if (row->code[0] == 0xf3) {
		failed |= cpu.gpr[1] != (resume == START ? 3u : 0u);
	}
	printf("%s %s %ld %ld %ld %ld %ld %04x %04x %u %s\n", pm ? "pm" : "rm",
		   row->name, due, bound, masked, wait, first, resume, cpu.ip,
		   cpu.gpr[1], failed ? "FAIL" : "ok");
	return failed;
}

static int repeat(PC* pc, const char* name, unsigned opcode, unsigned count,
				  unsigned setup, unsigned each) {
	enum { SRC = 0x10000, DST = 0x20000, REFERENCE = 0x30000, LENGTH = 65536 };
	const bool sector = opcode == 0x6d;
	const bool copy = opcode == 0xa4 || opcode == 0xa5;
	const bool source =
		copy || opcode == 0xa6 || opcode == 0xac || opcode == 0x6e;
	const bool destination = opcode != 0xac && opcode != 0x6e;
	const unsigned bytes = count * (sector ? 2 : opcode == 0xa5 ? 4 : 1);
	const unsigned si = source ? bytes : 0;
	const unsigned di = destination ? bytes : 0;
	const unsigned total = setup + count * each;
	const unsigned due = setup + count / 2 * each - 2;
	char* ram = pc->phys_mem;
	for (unsigned i = 0; i < LENGTH; i++) {
		ram[SRC + i] = (char)(i ^ (i >> 8));
	}
	CPUI386_State reference;
	int failed = 0;
	const unsigned slices[] = {0, 17, 64, 511};
	const unsigned irq_run = sizeof(slices) / sizeof(slices[0]);
	for (unsigned run = 0; run <= irq_run; run++) {
		const bool interrupted = run == irq_run;
		prepare(pc, 1);
		i8259_ioport_write(pc->pic, 0x21, 0xff);
		unsigned ip = START;
		if (sector) {
			ide_ioport_write(pc->ide, 6, 0xe0);
			ide_ioport_write(pc->ide, 2, 1);
			ide_ioport_write(pc->ide, 3, 0);
			ide_ioport_write(pc->ide, 4, 0);
			ide_ioport_write(pc->ide, 5, 0);
			ide_ioport_write(pc->ide, 7, 0x20);
			ram[ip++] = 0x66;
		}
		ram[ip++] = (char)0xf3;
		ram[ip++] = (char)opcode;
		ram[ip] = (char)0xf4;
		ram[HANDLER] = (char)0xcf;
		if (opcode == 0xa6) {
			memcpy(ram + DST, ram + SRC, bytes);
		} else {
			memset(ram + DST, opcode == 0xae ? 0x5a : 0, bytes);
		}
		cpui386_set_gpr(pc->cpu, 0, 0x5a);
		cpui386_set_gpr(pc->cpu, 1, count);
		cpui386_set_gpr(pc->cpu, 2, sector ? 0x1f0 : 0x80);
		cpui386_set_gpr(pc->cpu, 6, SRC);
		cpui386_set_gpr(pc->cpu, 7, DST);
		const long start = *pc->clock->counter;
		CPUI386_State cpu;
		if (interrupted) {
			cpui386_step(pc->cpu, due);
			const long wait = *pc->clock->counter - start - due;
			cpui386_get_state(pc->cpu, &cpu);
			failed |= wait != 2 || cpu.gpr[1] != count / 2 ||
					  cpu.gpr[6] != SRC + si / 2 || cpu.gpr[7] != DST + di / 2;
			i8259_ioport_write(pc->pic, 0x21, 0xfe);
			irq0(pc);
			cpui386_step(pc->cpu, 59);
			uint32_t resume;
			memcpy(&resume, ram + STACK - 12, 4);
			const long first = *pc->clock->counter - start - due;
			failed |= resume != START || first != wait + 59;
			printf("%s %u %u %ld %ld %04x %u ", name, due, each, wait, first,
				   resume, cpu.gpr[1]);
		} else if (run) {
			do {
				const long before = *pc->clock->counter;
				cpui386_step(pc->cpu, slices[run]);
				if (*pc->clock->counter == before) {
					return 1;
				}
				cpui386_get_state(pc->cpu, &cpu);
				if (before == start) {
					failed |= !cpu.gpr[1] || cpu.gpr[1] >= count;
				}
			} while (cpu.gpr[1]);
		}
		cpui386_step(pc->cpu, total + 5);
		cpui386_get_state(pc->cpu, &cpu);
		const long clocks =
			*pc->clock->counter - start - 5 - (interrupted ? 59 + 38 : 0);
		failed |= cpu.ip != ip || cpu.gpr[1] || cpu.gpr[7] != DST + di ||
				  cpu.gpr[6] != SRC + si ||
				  clocks != total + (interrupted ? setup : 0);
		if (interrupted) {
			printf("%ld ", clocks);
		}
		if (!run) {
			reference = cpu;
			memcpy(ram + REFERENCE, ram + DST, bytes);
			if (sector) {
				failed |= memcmp(ram + DST + 510, "\x55\xaa", 2) != 0;
			} else if (copy || opcode == 0xa6) {
				failed |= memcmp(ram + DST, ram + SRC, bytes) != 0;
			} else if (destination) {
				for (unsigned i = 0; i < bytes; i++) {
					failed |= ram[DST + i] != 0x5a;
				}
			}
		} else {
			failed |= memcmp(reference.gpr, cpu.gpr, sizeof(cpu.gpr)) != 0 ||
					  cpu.flags != reference.flags ||
					  memcmp(ram + REFERENCE, ram + DST, bytes) != 0;
		}
	}
	puts(failed ? "FAIL" : "ok");
	return failed;
}

static int nested(PC* pc) {
	prepare(pc, 1);
	char* ram = pc->phys_mem;
	const uint8_t outer[] = {0xf3, 0xa4, 0xf4};
	const uint8_t inner[] = {0x60, 0xf3, 0xac, 0x61, 0xcf};
	memcpy(ram + START, outer, sizeof(outer));
	memcpy(ram + HANDLER, inner, sizeof(inner));
	ram[TARGET] = (char)0xcf;
	memcpy(ram + 8 * 8, &(uint64_t){0x8f0000080000 | HANDLER}, 8);
	cpui386_set_gpr(pc->cpu, 1, 8);
	const long start = *pc->clock->counter;
	cpui386_step(pc->cpu, 5 + 4 * 4);
	irq0(pc);
	cpui386_step(pc->cpu, 59 + 18 + 5 + 2 * 5);
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	int failed = cpu.gpr[1] != 2;
	i8259_ioport_write(pc->pic, 0x20, 0x20);
	memcpy(ram + 8 * 8, &(uint64_t){0x8e0000080000 | TARGET}, 8);
	irq0(pc);
	cpui386_step(pc->cpu, 59);
	uint32_t resume;
	memcpy(&resume, ram + STACK - 12 - 32 - 12, 4);
	failed |= resume != HANDLER + 1;
	cpui386_step(pc->cpu, 256);
	cpui386_get_state(pc->cpu, &cpu);
	const long clocks =
		*pc->clock->counter - start - 2 * (59 + 38) - 18 - 24 - 5;
	failed |= clocks != 2 * 5 + 8 * 4 + 2 * 5 + 4 * 5 || cpu.ip != START + 2 ||
			  cpu.gpr[1] || cpu.gpr[6] != 0x4008 || cpu.gpr[7] != 0x5008 ||
			  cpu.gpr[4] != STACK;
	printf("nested resume %04x clocks %ld %s\n", resume, clocks,
		   failed ? "FAIL" : "ok");
	return failed;
}

static int invalid_prefix(PC* pc, uint8_t opcode) {
	prepare(pc, 1);
	char* ram = pc->phys_mem;
	memcpy(ram + 6 * 8, &(uint64_t){0x8e0000080000 | TARGET}, 8);
	const uint8_t code[] = {0xf2, opcode, 0xf4};
	memcpy(ram + START, code, sizeof(code));
	ram[TARGET] = (char)0xf4;
	cpui386_step(pc->cpu, 256);
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	uint32_t resume;
	memcpy(&resume, ram + STACK - 12, 4);
	const int failed = cpu.ip != TARGET || resume != START || cpu.gpr[1] != 4 ||
					   cpu.gpr[6] != 0x4000 || cpu.gpr[7] != 0x5000;
	printf("f2 %02x #UD resume %04x %s\n", opcode, resume,
		   failed ? "FAIL" : "ok");
	return failed;
}

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

int main(int argc, char** argv) {
	if (argc != 2) {
		return 2;
	}
	MachineConfig config = {.hardware = {.mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = 720,
								   .height = 480,
								   .cpu_gen = 3},
							.slice_us = 64,
							.hold_reset = true};
	Machine* machine = machine_new(&config, redraw, NULL, calloc(720 * 480, sizeof(uint16_t)));
	if (!machine) {
		return 1;
	}
	const Row rows[] = {
		{"callf", {0x9a, 0, TARGET >> 8}, {17, 34}, TARGET},
		{"retf", {0xcb}, {18, 32}, TARGET},
		{"iret", {0xcf}, {22, 38}, TARGET},
		{"div0", {0xf6, 0xf3}, {14 + 37, 14 + 59}, START},
		{"rep-movsb", {0xf3, 0xa4}, {5 + 4 * 4, 5 + 4 * 4}, START + 2},
		{"rep-movsb", {0xf3, 0xa4}, {5 + 4, 5 + 4}, START},
		{"in", {0xec}, {13 + 10, 7 + 10}, START + 1},
		{"out", {0xee}, {11 + 10, 5 + 10}, START + 1},
	};
	puts("mode operation due bound masked wait first resume ip ecx result");
	int failed = 0;
	for (int pm = 0; pm < 2; pm++) {
		for (unsigned i = 0; i < sizeof(rows) / sizeof(rows[0]); i++) {
			failed |= check(machine, &rows[i], pm);
		}
	}
	MachineBoot boot = {
		.clock = machine_speed("16mhz"), .memory = &zero_wait, .disk = argv[1]};
	if (machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	puts("operation due each wait first resume ecx clocks result");
	failed |= repeat(pc, "rep-insw-sector", 0x6d, 256, 7, 6 + 4);
	failed |= repeat(pc, "rep-movsb-64k", 0xa4, 65536, 5, 4);
	failed |= repeat(pc, "rep-movsd-64k", 0xa5, 16384, 5, 4);
	failed |= repeat(pc, "rep-stosb-64k", 0xaa, 65536, 5, 5);
	failed |= repeat(pc, "repe-cmpsb", 0xa6, 1024, 5, 9);
	failed |= repeat(pc, "repe-scasb", 0xae, 1024, 5, 8);
	failed |= repeat(pc, "rep-lodsb", 0xac, 1024, 5, 5);
	failed |= repeat(pc, "rep-outsb", 0x6e, 1024, 6, 5 + 10);
	failed |= nested(pc);
	failed |= invalid_prefix(pc, 0x6c);
	failed |= invalid_prefix(pc, 0x6e);
	return failed;
}
