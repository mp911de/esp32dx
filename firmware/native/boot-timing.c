#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

static void redraw(void* context, int x, int y, int width, int height) {
	(void)context;
	(void)x;
	(void)y;
	(void)width;
	(void)height;
}

static unsigned cmos(PC* pc, unsigned index) {
	cmos_ioport_write(pc->cmos, 0x70, index);
	return cmos_ioport_read(pc->cmos, 0x71);
}

static long instruction(PC* pc, unsigned port, unsigned iterations) {
	cpui386_set_gpr(pc->cpu, 1, 4);
	cpui386_set_gpr(pc->cpu, 2, port);
	const long start = *pc->clock->counter;
	for (unsigned i = 0; i < iterations; i++) {
		cpui386_step(pc->cpu, 1);
	}
	return *pc->clock->counter - start;
}

static uint64_t pit_due(PC* pc) {
	for (GuestTimer* t = pc->clock->head; t; t = t->next) {
		if (t->opaque == pc->pit) {
			return t->due;
		}
	}
	exit(1);
}

static int word_copy(Machine* machine, MachineBoot boot, unsigned offset) {
	if (machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	const uint8_t code[] = {0xa1,       offset, 0x20, 0xa3,
							offset + 4, 0x20,   0x50, 0x5b};
	memcpy(pc->phys_mem + 0xffff0, code, sizeof(code));
	cpui386_set_gpr(pc->cpu, 4, 0x3002 + offset);
	char* source = pc->phys_mem + 0x2000 + offset;
	memcpy(source, "AB", 2);
	memset(source + 4, 0, 2);
	const MemoryWaits waits = boot.memory ? *boot.memory : boot.clock->memory;
	const long extra = waits.read_wait + waits.write_wait;
	const long expected = 4 + 2 + extra + (offset == 3 ? 4 + extra : 0);
	const long clocks = instruction(pc, 0, 2);
	printf("word offset %u clocks %ld/%ld\n", offset, clocks, expected);
	const long stack = instruction(pc, 0, 2);
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	printf("stack offset %u clocks %ld/%ld\n", offset, stack, expected);
	return clocks != expected || memcmp(source + 4, source, 2) ||
		   stack != expected || cpu.gpr[3] != 0x4241;
}

static int split_repeat(Machine* machine, MachineBoot boot, uint8_t opcode,
						unsigned port, int aligned, int extra) {
	if (machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	const uint8_t code[] = {0xf3, opcode};
	memcpy(pc->phys_mem + 0xffff0, code, sizeof(code));
	cpui386_set_gpr(pc->cpu, 1, 2);
	cpui386_set_gpr(pc->cpu, 2, port);
	cpui386_set_gpr(pc->cpu, 6, 0x2003);
	cpui386_set_gpr(pc->cpu, 7, 0x3003);
	const long start = *pc->clock->counter;
	cpui386_step(pc->cpu, aligned + 1);
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	const long clocks = *pc->clock->counter - start;
	printf("REP %02x clocks %ld/%d remaining %u\n", opcode, clocks,
		   aligned + extra, cpu.gpr[1]);
	return cpu.gpr[1] != 1 || clocks != aligned + extra;
}

static int page_boundary(Machine* machine, MachineBoot boot) {
	if (machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	const uint8_t code[] = {0xa0, 0xff, 0x2f, 0xa2, 0xff, 0x3f, 0x66,
							0xa1, 0xff, 0x2f, 0x66, 0xa3, 0xff, 0x3f};
	memcpy(pc->phys_mem + 0xffff0, code, sizeof(code));
	memcpy(pc->phys_mem + 0x2fff, "data", 4);
	memset(pc->phys_mem + 0x3fff, 0, 4);
	const long byte = 4 + boot.memory->read_wait + 2 + boot.memory->write_wait;
	const long dword =
		byte + 4 + boot.memory->read_wait + boot.memory->write_wait;
	return instruction(pc, 0, 2) != byte || instruction(pc, 0, 2) != dword ||
		   memcmp(pc->phys_mem + 0x3fff, "data", 4);
}

static int measure(Machine* machine, MachineBoot boot) {
	if (!boot.clock || machine_boot(machine, boot)) {
		return 1;
	}
	PC* pc = machine_pc(machine);
	CPUI386_State cpu;
	cpui386_get_state(pc->cpu, &cpu);
	const unsigned equipment = cmos(pc, 0x14);
	const unsigned memory = cmos(pc, 0x17) | (cmos(pc, 0x18) << 8);
	const unsigned tested = cmos(pc, 0x30) | (cmos(pc, 0x31) << 8);
	const unsigned char code[] = {0xec, 0xf3, 0x6c, 0xf3, 0x6d, 0xf3, 0x6e,
								  0xf3, 0x6f, 0x66, 0xed, 0xed, 0xf4};
	memcpy(pc->phys_mem + 0xffff0, code, sizeof(code));
	const uint64_t start = clock_now(pc->clock);
	long clocks[7];
	const unsigned ports[] = {0x61, 0x170, 0x170, 0x170, 0x170, 0x3cc, 0x22e};
	cpui386_set_gpr(pc->cpu, 6, 0x1000);
	ide_ioport_write(pc->ide2, 6, 0xa0);
	ide_ioport_write(pc->ide2, 7, 0xa1);
	long total = 0;
	for (unsigned i = 0; i < 7; i++) {
		if (i == 3) {
			ide_ioport_write(pc->ide2, 7, 0xa0);
		}
		clocks[i] = instruction(pc, ports[i], i >= 1 && i <= 4 ? 4 : 1);
		total += clocks[i];
	}
	const uint64_t elapsed = clock_now(pc->clock) - start;
	i8254_ioport_write(pc->pit, 3, 0x34);
	i8254_ioport_write(pc->pit, 0, 0xa9);
	i8254_ioport_write(pc->pit, 0, 4);
	const uint64_t first = pit_due(pc);
	for (int i = 0; i < 20; i++) {
		if (machine_step(machine) != MACHINE_RUNNING) {
			return 1;
		}
	}
	const uint64_t period = pit_due(pc) - first;
	printf("%s %d %u %u %u %llu", boot.clock->name, boot.fpu, equipment, memory,
		   tested, (unsigned long long)period);
	const unsigned mhz = boot.clock->clock_hz / 1000000;
	const long byte = (6 * mhz + 7) / 8 - 2;
	const long word = (3 * mhz + 7) / 8 - 2;
	const long expected[] = {
		13 + byte,
		13 + 4 * (6 + byte + boot.clock->memory.write_wait),
		13 + 4 * (6 + word + boot.clock->memory.write_wait),
		12 + 4 * (5 + byte + boot.clock->memory.read_wait),
		12 + 4 * (5 + word + boot.clock->memory.read_wait),
		13 + byte,
		13 + (12 * mhz + 7) / 8 - 2};
	int failed = (unsigned char)pc->phys_mem[0] != 0xc0 ||
				 (ide_ioport_read(pc->ide2, 7) & 8) ||
				 equipment != 2u * boot.fpu || !!(cpu.cr0 & 16) != boot.fpu ||
				 memory != 15360 || tested != memory ||
				 period != 1193ULL * 1000000000 / PIT_FREQ ||
				 elapsed != (uint64_t)total * 1000 / mhz;
	for (unsigned i = 0; i < 7; i++) {
		printf(" %ld/%ld", clocks[i], expected[i]);
		failed |= clocks[i] != expected[i];
	}
	puts(failed ? " FAIL" : " ok");
	cmos_set(pc->cmos, 0x17, 1);
	cmos_set(pc->cmos, 0x30, 1);
	return failed;
}

int main(int argc, char** argv) {
	if (argc != 4) {
		return 2;
	}
	MachineConfig config = {.hardware = {.mem_size = 16 * 1024 * 1024,
								   .vga_mem_size = 2 * 1024 * 1024,
								   .width = 720,
								   .height = 480,
								   .cpu_gen = 3,
								   .fill_cmos = 1},
							.slice_us = 64,
							.hold_reset = true};
	Machine* machine = machine_new(&config, redraw, NULL, calloc(720 * 480, sizeof(uint16_t)));
	if (!machine) {
		return 1;
	}
	puts(
		"Clock 387 CMOS14 installed tested PIT-ns in rep-insb rep-insw "
		"rep-outsb rep-outsw in32 in16-on-8");
	MachineBoot boot = {.clock = machine_speed(argv[1]),
						.fpu = strcmp(argv[3], "on") == 0};
	if (measure(machine, boot)) {
		return 1;
	}
	boot.clock = machine_speed(argv[2]);
	boot.fpu = !boot.fpu;
	if (measure(machine, boot) || word_copy(machine, boot, 3)) {
		return 1;
	}
	const MemoryWaits dram = {1, 2};
	boot.memory = &dram;
	const int word = (3 * (boot.clock->clock_hz / 1000000) + 7) / 8 - 2;
	return word_copy(machine, boot, 1) || word_copy(machine, boot, 3) ||
		   page_boundary(machine, boot) ||
		   split_repeat(machine, boot, 0xa5, 0, 5 + 4 + 1 + 2, 3 + 4) ||
		   split_repeat(machine, boot, 0x6d, 0x1ce, 13 + 6 + word + 2, 4) ||
		   split_repeat(machine, boot, 0x6f, 0x3c4, 12 + 5 + word + 1, 3);
}
