#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "machine-core.h"

enum {
	CODE = 0x08,
	TABLE = 0x10,
	ABSENT = 0x18,
	DATA = 0x20,
	SHORT_DATA = 0x28,
	USER_CODE = 0x30,
	USER_DATA = 0x38,
	TASK = 0x40,
	GATE = 0x48,
	RING1_STACK = 0x50,
	WORD_STACK = 0x58,
	ABSENT_STACK = 0x60,
	RING1_CODE = 0x68,
	BUSY_TSS = 0x70,
	WRAP_DATA = 0x78,
	FPU_DATA = 0x80,
	FPU_SHORT = 0x88,
	FPU_EDGE = 0x90,
	FPU_PAGED = 0x98,
	FPU_TOP = 0xa0,
	TASK286 = 0xa8,
	START = 0x1007,
};

static int failures;

static void check(const char* name, bool pass) {
	printf("%s %s\n", pass ? "ok" : "FAIL", name);
	failures += !pass;
}

static void roms(PC* pc) {
	const u8 bios[] = {0x5a};
	const u8 vga[] = {0xa5};
	machine_roms(bios, sizeof(bios), vga, sizeof(vga));
	pc->bios = ":bios";
	pc->vga_bios = ":vgabios";
	load_bios_and_reset(pc);
	PC other = {.phys_mem = bigmalloc(0x100000)};
	other.cpu = cpui386_new(3, other.phys_mem, 0x100000, NULL);
	load_bios_and_reset(&other);
	cpui386_reset_pm(other.cpu, 0);
	u8 value;
	check("no ROM leaves RAM", cpu_store8(other.cpu, 3, 0xc0800, 0x77) &&
								   cpu_load8(other.cpu, 3, 0xc0800, &value) &&
								   value == 0x77);
	cpui386_delete(other.cpu);
	free(other.phys_mem);

	CPUI386* cpu = pc->cpu;
	cpui386_reset_pm(cpu, 0);
	u16 word;
	check("VGA ROM remains visible",
		  cpu_load8(cpu, 3, 0xc0000, &value) && value == 0xa5);
	check("hole ends at BIOS",
		  cpu_load16(cpu, 3, 0xffffe, &word) && word == 0x5aff);
	check("word across VGA padding", cpu_store16(cpu, 3, 0xc07ff, 0x4433) &&
										 cpu_load16(cpu, 3, 0xc07ff, &word) &&
										 word == 0xff33);
	const u8 access[] = {0xa0, 0x00, 0x00, 0x0c, 0x00, 0xa2, 0x00, 0x08,
						 0x0c, 0x00, 0xa0, 0x00, 0x08, 0x0c, 0x00, 0xf4};
	memcpy(pc->phys_mem + 0x1000, access, sizeof(access));
	cpui386_reset_pm(cpu, 0x1000);
	cpui386_step(cpu, 200);
	check("mixed page reads open bus and drops writes",
		  (cpu_getax(cpu) & 255) == 255 && pc->phys_mem[0xc0800] == 0);
	pc->bios = pc->vga_bios = NULL;
	load_bios_and_reset(pc);
	cpui386_reset_pm(cpu, 0);
	check("removing ROM restores RAM", cpu_store8(cpu, 3, 0xc0800, 0x33) &&
										   cpu_load8(cpu, 3, 0xc0800, &value) &&
										   value == 0x33);
	machine_roms(NULL, 0, NULL, 0);
}

static int irq(void* unused) {
	(void)unused;
	return 8;
}

static void prepare(PC* pc, u32 ring1_stack_top) {
	const u8 lgdt[] = {0x0f, 0x01, 0x15, 0x00, 0x01, 0x00, 0x00};
	const u8 gdtr[] = {0xaf, 0, 0, 2, 0, 0};
	const u8 gdt[][8] = {
		[CODE / 8] = {0xff, 0xff, 0, 0, 0, 0x9a, 0xcf, 0},
		[TABLE / 8] = {0, 0, 0, 0, 0, 0x82, 0, 0},
		[ABSENT / 8] = {0, 0, 0, 0, 0, 0x02, 0, 0},
		[DATA / 8] = {0xff, 0xff, 0, 0, 0, 0x92, 0xcf, 0},
		[SHORT_DATA / 8] = {0x17, 0, 0, 0x50, 0, 0x92, 0x40, 0},
		[USER_CODE / 8] = {0xff, 0xff, 0, 0, 0, 0xfa, 0xcf, 0},
		[USER_DATA / 8] = {0xff, 0xff, 0, 0, 0, 0xf2, 0xcf, 0},
		[TASK / 8] = {0x67, 0, 0, 0x58, 0, 0x89, 0, 0},
		[GATE / 8] = {0, 0x30, RING1_CODE, 0, 0, 0xec, 0, 0},
		[RING1_STACK / 8] = {0x0f, 0, 0, 0x50, 0, 0xb2, 0x40, 0},
		[WORD_STACK / 8] = {0xff, 0xff, 0, 0, 0, 0x92, 0, 0},
		[ABSENT_STACK / 8] = {0xff, 0xff, 0, 0, 0, 0x72, 0xcf, 0},
		[RING1_CODE / 8] = {0xff, 0xff, 0, 0, 0, 0xba, 0xcf, 0},
		[BUSY_TSS / 8] = {0x67, 0, 0, 0, 0, 0x0b, 0, 0},
		[WRAP_DATA / 8] = {0xff, 0xff, 0x05, 0x50, 0, 0x92, 0xcf, 0},
		[FPU_DATA / 8] = {0xff, 0xff, 0, 0x50, 0, 0x92, 0xcf, 0},
		[FPU_SHORT / 8] = {0xfd, 0xff, 0, 0x50, 0, 0x92, 0, 0},
		[FPU_EDGE / 8] = {0xfe, 0xff, 0, 0x50, 0, 0x92, 0, 0},
		[FPU_PAGED / 8] = {0xff, 0xff, 0xff, 0x0f, 0x40, 0x92, 0, 0},
		[FPU_TOP / 8] = {0xff, 0xff, 0xfe, 0xff, 0xff, 0x92, 0, 0xff},
		[TASK286 / 8] = {0x2b, 0, 0, 0x59, 0, 0x81, 0, 0},
	};
	const u32 task[] = {0, 0x4000, DATA, ring1_stack_top, RING1_STACK | 1};
	const u8 undefined[] = {0x0f, 0x0b};
	char* ram = pc->phys_mem;
	memset(ram, 0, 0x8000);
	memcpy(ram + 0x100, gdtr, sizeof(gdtr));
	memcpy(ram + 0x200, gdt, sizeof(gdt));
	memcpy(ram + 0x5800, task, sizeof(task));
	memcpy(ram + 0x1000, lgdt, sizeof(lgdt));
	ram[0x2000] = (char)0xf4;
	memcpy(ram + 0x3000, undefined, sizeof(undefined));
}

static u32 word(PC* pc, u32 address) {
	u32 value;
	memcpy(&value, pc->phys_mem + address, sizeof(value));
	return value;
}

static CPUI386_State run(PC* pc, const u8* code, size_t size, int handler) {
	const u8 gate[] = {0, 0x20, CODE, 0, 0, 0x8e, 0, 0};
	memcpy(pc->phys_mem + START, code, size);
	memcpy(pc->phys_mem + handler * 8, gate, sizeof(gate));
	cpui386_reset_pm(pc->cpu, 0x1000);
	cpui386_set_gpr(pc->cpu, 4, 0x4000);
	cpui386_step(pc->cpu, 200);
	cpui386_step(pc->cpu, 200);
	CPUI386_State state;
	cpui386_get_state(pc->cpu, &state);
	return state;
}

static void fault(PC* pc, const char* name, const u8* instruction, size_t size,
				  int handler, u32 error) {
	char* ram = pc->phys_mem;
	prepare(pc, 0);
	u32 ip = START;
	u32 idt = 0;
	if (handler == 14) {
		const u8 enable_paging[] = {0x0f, 0x01, 0x1d, 0x10, 0x01, 0,   0,
									0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0};
		const u8 idtr[] = {0xff, 3, 0xf8, 0x4f, 0, 0};
		const u32 directory = 0x7003;
		const u32 pages[] = {3, 0x1003, 0x2003, 0x3003, 0, 0x5003};
		idt = 0x4ff8;
		memcpy(ram + 0x110, idtr, sizeof(idtr));
		memcpy(ram + 0x6000, &directory, sizeof(directory));
		memcpy(ram + 0x7000, pages, sizeof(pages));
		memcpy(ram + ip, enable_paging, sizeof(enable_paging));
		ip += sizeof(enable_paging);
	}
	if (handler == 12) {
		const u8 stack[] = {0xff, 0x3e, 0, 0, 0, 0x96, 0x40, 0};
		const u8 load_ss[] = {0x8e, 0xd0};
		memcpy(ram + 0x210, stack, sizeof(stack));
		memcpy(ram + ip, load_ss, sizeof(load_ss));
		ip += sizeof(load_ss);
	}
	memcpy(ram + ip, instruction, size);
	if (handler) {
		const u8 gate[] = {0, 0x20, 8, 0, 0, 0x8e, 0, 0};
		memcpy(ram + idt + handler * 8, gate, sizeof(gate));
	}
	CPUI386* cpu = pc->cpu;
	cpui386_reset_pm(cpu, 0x1000);
	cpui386_set_gpr(cpu, 4, 0x4000);
	if (handler == 12) {
		cpui386_set_gpr(cpu, 0, 0x10);
	}
	if (handler == 14) {
		cpui386_set_gpr(cpu, 0, 0x80000001);
		cpui386_set_gpr(cpu, 3, 0x6000);
	}
	cpui386_step(cpu, 200);
	if (*instruction == 0xf4) {
		cpu_setflags(cpu, 0x200, 0);
		cpui386_raise_irq(cpu);
		cpui386_step(cpu, 200);
	}
	if (!handler) {
		long cycle = cpui386_get_cycle(cpu);
		cpui386_step(cpu, 100);
		check(name, cpui386_shutdown(cpu) && cpui386_get_cycle(cpu) == cycle);
		cpui386_reset(cpu);
		check("reset leaves shutdown", !cpui386_shutdown(cpu));
		return;
	}
	cpui386_step(cpu, 200);
	CPUI386_State state;
	cpui386_get_state(cpu, &state);
	u32 frame[2];
	memcpy(frame, ram + 0x3ff0, sizeof(frame));
	check(name, !cpui386_shutdown(cpu) && state.ip == 0x2000 &&
					state.gpr[4] == 0x3ff0 && frame[0] == error &&
					frame[1] == ip + (*instruction == 0xf4) &&
					(handler != 14 || state.cr2 == idt));
}

static void supervisor_write(PC* pc) {
	const u8 code[] = {0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0, 0xc6, 0x05, 0x00,
					   0x50, 0x00, 0x00, 0x77, 0x0f, 0x20, 0xc1, 0xf4};
	const u32 directory = 0x7003;
	const u32 pages[] = {3, 0x1003, 0x2003, 0x3003, 0x4003, 0x5001};
	char* ram = pc->phys_mem;
	memset(ram, 0, 0x8000);
	memcpy(ram + 0x1000, code, sizeof(code));
	memcpy(ram + 0x6000, &directory, sizeof(directory));
	memcpy(ram + 0x7000, pages, sizeof(pages));
	CPUI386* cpu = pc->cpu;
	cpui386_reset_pm(cpu, 0x1000);
	cpui386_set_gpr(cpu, 0, 0xe0050021);
	cpui386_set_gpr(cpu, 3, 0x6000);
	cpui386_step(cpu, 200);
	CPUI386_State state;
	cpui386_get_state(cpu, &state);
	check("supervisor writes a read-only page",
		  !cpui386_shutdown(cpu) && (u8)ram[0x5000] == 0x77);
	check("control register 0 keeps the bits of a 386",
		  state.gpr[1] == 0x80000001);
}

static void stack(PC* pc) {
	const u8 code[] = {0xbc, 0x01, 0x00, 0xcd, 0x03};
	memcpy(pc->phys_mem + 0xffff0, code, sizeof(code));
	cpui386_reset(pc->cpu);
	cpui386_step(pc->cpu, 100);
	check("interrupt onto a stack across the segment limit stops CPU",
		  cpui386_shutdown(pc->cpu));
}

static void strings(PC* pc) {
	const u8 fill[] = {0x66, 0xb8, 0x28, 0x00, 0x8e, 0xc0, 0x31,
					   0xff, 0xb9, 0x08, 0x00, 0x00, 0x00, 0xb8,
					   0x5a, 0x5a, 0x5a, 0x5a, 0xf3, 0xab};
	const u8 copy[] = {0x66, 0xb8, 0x28, 0x00, 0x8e, 0xc0, 0xbe,
					   0x00, 0x70, 0x00, 0x00, 0x31, 0xff, 0xb9,
					   0x08, 0x00, 0x00, 0x00, 0xf3, 0xa5};
	prepare(pc, 0);
	CPUI386_State state = run(pc, fill, sizeof(fill), 13);
	check("REP STOS faults at the element past the segment limit",
		  state.ip == 0x2000 && word(pc, 0x3ff0) == 0 &&
			  word(pc, 0x3ff4) == START + 18 && state.gpr[1] == 2 &&
			  state.gpr[7] == 0x18 && word(pc, 0x5014) == 0x5a5a5a5a &&
			  word(pc, 0x5018) == 0);
	prepare(pc, 0);
	memset(pc->phys_mem + 0x7000, 0xa5, 32);
	state = run(pc, copy, sizeof(copy), 13);
	check("REP MOVS faults at the element past the segment limit",
		  state.ip == 0x2000 && word(pc, 0x3ff0) == 0 &&
			  word(pc, 0x3ff4) == START + 18 && state.gpr[1] == 2 &&
			  state.gpr[6] == 0x7018 && state.gpr[7] == 0x18 &&
			  word(pc, 0x5014) == 0xa5a5a5a5 && word(pc, 0x5018) == 0);
	const u8 wrap[] = {0x66, 0xb8, WRAP_DATA, 0x00, 0x8e, 0xc0, 0xbf,
					   0xfb, 0xff, 0xff, 0xff, 0xb9, 0x03, 0x00,
					   0x00, 0x00, 0xb8, 0x5a, 0x5a, 0x5a, 0x5a,
					   0xf3, 0xab};
	prepare(pc, 0);
	state = run(pc, wrap, sizeof(wrap), 13);
	check("REP STOS faults at the element that wraps the 32-bit offset",
		  state.ip == 0x2000 && word(pc, 0x3ff0) == 0 &&
			  word(pc, 0x3ff4) == START + 21 && state.gpr[1] == 2 &&
			  state.gpr[7] == 0xffffffff && word(pc, 0x5000) == 0x5a5a5a5a &&
			  word(pc, 0x5004) == 0);
}

static void rings(PC* pc) {
	const u8 call[] = {0x66, 0xb8, 0x40, 0x00, 0x0f, 0x00, 0xd8, 0x6a,
					   0x3b, 0x68, 0x00, 0x48, 0x00, 0x00, 0x6a, 0x02,
					   0x6a, 0x33, 0x68, 0x1f, 0x10, 0x00, 0x00, 0xcf,
					   0x9a, 0x00, 0x00, 0x00, 0x00, 0x4b, 0x00};
	const u8 leave[] = {0x6a, 0x63, 0x68, 0x00, 0x48, 0x00, 0x00, 0x6a,
						0x33, 0x68, 0x00, 0x20, 0x00, 0x00, 0xcb};
	const u8 virtual[] = {0x66, 0xb8, 0x40, 0x00, 0x0f, 0x00, 0xd8, 0x6a,
						  0x3b, 0x68, 0x00, 0x48, 0x00, 0x00, 0x6a, 0x02,
						  0x6a, 0x33, 0x68, 0x1f, 0x10, 0x00, 0x00, 0xcf,
						  0x68, 0x02, 0x00, 0x02, 0x00, 0x6a, 0x33, 0x68,
						  0x2c, 0x10, 0x00, 0x00, 0xcf, 0x0f, 0x0b};
	prepare(pc, 16);
	CPUI386_State state = run(pc, call, sizeof(call), 6);
	check("call gate frame fills the inner stack",
		  state.ip == 0x2000 && word(pc, 0x3fec) == 0x3000 &&
			  word(pc, 0x3ff0) == (RING1_CODE | 1) && word(pc, 0x3ff8) == 0 &&
			  word(pc, 0x3ffc) == (RING1_STACK | 1) &&
			  word(pc, 0x5000) == START + 31 &&
			  word(pc, 0x5004) == (USER_CODE | 3) &&
			  word(pc, 0x5008) == 0x4800 &&
			  word(pc, 0x500c) == (USER_DATA | 3));
	prepare(pc, 12);
	state = run(pc, call, sizeof(call), 12);
	check("call gate to a short inner stack delivers stack fault",
		  state.ip == 0x2000 && word(pc, 0x3fe8) == RING1_STACK &&
			  word(pc, 0x3fec) == START + 24 &&
			  word(pc, 0x3ff0) == (USER_CODE | 3) &&
			  word(pc, 0x3ff8) == 0x4800 &&
			  word(pc, 0x3ffc) == (USER_DATA | 3));
	char* ram = pc->phys_mem;
	u8 parameters[sizeof(call)];
	memcpy(parameters, call, sizeof(call));
	memcpy(parameters + 10, (const u8[]){0xfe, 0xff, 0xff, 0xff}, 4);
	prepare(pc, 16);
	ram[0x200 + GATE + 4] = 2;
	memset(ram + 0x5810, 0, 4);
	state = run(pc, parameters, sizeof(parameters), 10);
	check("call gate checks the new stack before it reads the parameters",
		  state.ip == 0x2000 && word(pc, 0x3fe8) == 0 &&
			  word(pc, 0x3fec) == START + 24 &&
			  word(pc, 0x3ff0) == (USER_CODE | 3) &&
			  word(pc, 0x3ff8) == 0xfffffffe &&
			  word(pc, 0x3ffc) == (USER_DATA | 3));
	u8 jump[sizeof(call)];
	memcpy(jump, call, sizeof(call));
	jump[24] = 0xea;
	prepare(pc, 16);
	state = run(pc, jump, sizeof(jump), 13);
	check("jump through a call gate to inner code delivers general protection",
		  state.ip == 0x2000 && word(pc, 0x3fe8) == RING1_CODE &&
			  word(pc, 0x3fec) == START + 24 &&
			  word(pc, 0x3ff0) == (USER_CODE | 3) &&
			  word(pc, 0x3ff8) == 0x4800 &&
			  word(pc, 0x3ffc) == (USER_DATA | 3));
	prepare(pc, 0);
	state = run(pc, leave, sizeof(leave), 12);
	check("far return to an absent outer stack delivers stack fault",
		  state.ip == 0x2000 && state.gpr[4] == 0x3fe0 &&
			  word(pc, 0x3fe0) == ABSENT_STACK &&
			  word(pc, 0x3fe4) == START + 14 && word(pc, 0x3fe8) == CODE);
	prepare(pc, 0);
	state = run(pc, virtual, sizeof(virtual), 6);
	check("IRET outside ring 0 leaves VM clear",
		  state.ip == 0x2000 && word(pc, 0x3fec) == START + 37 &&
			  word(pc, 0x3ff0) == (USER_CODE | 3) &&
			  !(word(pc, 0x3ff4) & 0x20000));
	const u8 task286[] = {0x66, 0xb8, TASK286, 0x00, 0x0f, 0x00, 0xd8, 0x6a,
						  0x00, 0x6a, 0x00, 0x6a, 0x00, 0x6a, 0x00, 0x6a,
						  0x00, 0x68, 0x00, 0x10, 0x00, 0x00, 0x68, 0x02,
						  0x00, 0x02, 0x00, 0x6a, 0x00, 0x68, 0x2a, 0x10,
						  0x00, 0x00, 0xcf, 0x0f, 0x0b};
	prepare(pc, 0);
	memcpy(pc->phys_mem + 0x5902, (const u16[]){0x4800, DATA}, 4);
	state = run(pc, task286, sizeof(task286), 6);
	check("fault in virtual 8086 mode with a 286 TSS takes its ring 0 stack",
		  state.ip == 0x2000 && state.gpr[4] == 0x47dc &&
			  word(pc, 0x47dc) == START + 35 && word(pc, 0x47e0) == 0 &&
			  (word(pc, 0x47e4) & 0x20000) && word(pc, 0x47e8) == 0x1000 &&
			  word(pc, 0x47ec) == 0);
}

static void operand(PC* pc, const char* name, const u8* code, size_t size,
					int handler, u32 frame, u32 offset) {
	prepare(pc, 0);
	pc->phys_mem[0] = DATA;
	CPUI386_State state = run(pc, code, size, handler);
	check(name, state.ip == 0x2000 && word(pc, frame) == 0 &&
					word(pc, frame + 4) == START + offset);
}

static void operands(PC* pc) {
	const u8 pointer[] = {0x0f, 0xb2, 0x25, 0xfc, 0xff, 0xff, 0xff};
	const u8 jump[] = {0xff, 0x2d, 0xfc, 0xff, 0xff, 0xff};
	const u8 bound[] = {0x31, 0xc0, 0x62, 0x05, 0xfc, 0xff, 0xff, 0xff};
	const u8 table[] = {0x0f, 0x01, 0x15, 0xfe, 0xff, 0xff, 0xff};
	const u8 pop[] = {0x66, 0xb8, 0x58, 0x00, 0x8e, 0xd0, 0xbc,
					  0xf9, 0xff, 0x00, 0x00, 0x66, 0x61};
	operand(pc, "far pointer across the end of the segment faults", pointer,
			sizeof(pointer), 13, 0x3ff0, 0);
	operand(pc, "indirect far jump across the end of the segment faults", jump,
			sizeof(jump), 13, 0x3ff0, 0);
	operand(pc, "BOUND operand across the end of the segment faults", bound,
			sizeof(bound), 13, 0x3ff0, 2);
	operand(pc, "LGDT operand across the end of the segment faults", table,
			sizeof(table), 13, 0x3ff0, 0);
	memset(pc->phys_mem + 0xffe0, 0, 32);
	operand(pc, "POPA across the stack limit faults", pop, sizeof(pop), 12,
			0xffe9, 11);
}

static const struct {
	const char* name;
	u16 offset, limit;
	int absent, handler;
	u32 cr2;
} overruns[] = {
	{"first byte past the limit", 0xfffe, 0xfffd, 0, 13, 0},
	{"first page absent", 0xfffe, 0xffff, 4, 14, 0x410ffd},
	{"last byte past the limit", 0xfffc, 0xfffe, 0, 13, 0},
	{"last page absent", 0xfffe, 0xffff, 2, 14, 0x401000},
	{"middle byte past the limit", 0xfffe, 0xfffe, 0, 9, 0},
	{"middle page absent", 0xfffe, 0xffff, 1, 9, 0},
	{"first page absent, middle past the limit", 0xfffe, 0xfffe, 4, 14, 0x410ffd},
	{"last page and middle page absent", 0xfffe, 0xffff, 3, 14, 0x401000},
	{"first page absent, last byte past the limit", 0xfffc, 0xfffe, 4, 13, 0},
};

static void overrun(PC* pc) {
	const u32 frames[] = {0xa003, 0xb003, 0xc003};
	const u32 slots[] = {0x9000, 0x9004, 0x9040};
	const u8 zero[8] = {0};
	char* ram = pc->phys_mem;
	cpui386_enable_fpu(pc->cpu);
	for (size_t i = 0; i < sizeof(overruns) / sizeof(*overruns); i++) {
		u8 code[] = {0xb8, 0x01, 0x00, 0x00, 0x80, 0xbb, 0x00, 0x60, 0x00,
					 0x00, 0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0, 0x66, 0xb8,
					 FPU_PAGED, 0x00, 0x8e, 0xd8, 0xd9, 0xe8, 0x67, 0xd9,
					 0x16, (u8)overruns[i].offset, overruns[i].offset >> 8, 0xf4};
		prepare(pc, 0);
		memcpy(ram + 0x200 + FPU_PAGED, &overruns[i].limit, 2);
		for (u32 page = 0; page < 8; page++) {
			u32 entry = page << 12 | 3;
			memcpy(ram + 0x7000 + page * 4, &entry, 4);
		}
		memset(ram + 0x9000, 0, 0x4000);
		memcpy(ram + 0x6000, (const u32[]){0x7003, 0x9003}, 8);
		for (int k = 0; k < 3; k++) {
			if (!(overruns[i].absent >> k & 1)) {
				memcpy(ram + slots[k], &frames[k], 4);
			}
		}
		CPUI386_State state = run(pc, code, sizeof(code), overruns[i].handler);
		bool fault = overruns[i].handler != 9;
		bool bits = word(pc, 0x6004) == (overruns[i].handler == 14 ? 0x9023u : 0x9003u);
		for (int k = 0; k < 3; k++) {
			bits &= word(pc, slots[k]) == (overruns[i].absent >> k & 1 ? 0 : frames[k]);
		}
		char name[96];
		snprintf(name, sizeof(name), "FST m32 with %s delivers %d", overruns[i].name,
				 overruns[i].handler);
		check(name, state.ip == 0x2000 && state.gpr[4] == (fault ? 0x3ff0u : 0x3ff4u) &&
						word(pc, 0x3ff8) == CODE &&
						(!fault || word(pc, 0x3ff0) == (overruns[i].handler == 14 ? 2u : 0u)) &&
						state.cr2 == overruns[i].cr2 && bits && !memcmp(ram + 0xcff8, zero, 8) &&
						!memcmp(ram + 0xaff8, zero, 8) && !memcmp(ram + 0xb000, zero, 8));
	}
	cpui386_remove_fpu(pc->cpu);
}

static void linear_wrap(PC* pc) {
	const u8 code[] = {0xb8, 0x01, 0x00, 0x00, 0x80, 0xbb, 0x00, 0x60,
					   0x00, 0x00, 0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0,
					   0x66, 0xb8, FPU_TOP, 0x00, 0x8e, 0xd8, 0xd9, 0xeb,
					   0x67, 0xdd, 0x16, 0xfc, 0xff, 0xf4};
	const u8 pi[] = {0x18, 0x2d, 0x44, 0x54, 0xfb, 0x21, 0x09, 0x40};
	char* ram = pc->phys_mem;
	cpui386_enable_fpu(pc->cpu);
	prepare(pc, 0);
	for (u32 page = 0; page < 16; page++) {
		u32 entry = page << 12 | 3;
		memcpy(ram + 0x7000 + page * 4, &entry, 4);
	}
	memset(ram + 0x9000, 0, 0x2000);
	memset(ram + 0xfff8, 0, 8);
	memcpy(ram + 0x6000, (const u32[]){0x7003}, 4);
	memcpy(ram + 0x6ffc, (const u32[]){0x9003}, 4);
	memcpy(ram + 0x9ffc, (const u32[]){0xa003}, 4);
	CPUI386_State state = run(pc, code, sizeof(code), 14);
	check("FPU operand across linear address 0 stores without a fault",
		  state.ip == START + 29 && !memcmp(ram + 0xfffa, pi, 4) &&
			  !memcmp(ram + 0xaffe, pi + 4, 2) && !memcmp(ram, pi + 6, 2));
	cpui386_remove_fpu(pc->cpu);
}

static void split(PC* pc, bool interrupt) {
	const u8 code[] = {0xb8, 0x01, 0x00, 0x00, 0x80, 0xbb, 0x00, 0x60, 0x00,
					   0x00, 0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0, 0x66, 0xb8,
					   TABLE, 0x00, 0x0f, 0x00, 0xd0, 0x6a, 0x0c, 0x68,
					   0x00, 0x20, 0x00, 0x00, 0xcb};
	const u8 ud[] = {0x0f, 0x0b};
	const u8 gate[] = {0, 0x20, 0x0c, 0, 0, 0x8e, 0, 0};
	char* ram = pc->phys_mem;
	prepare(pc, 0);
	for (u32 page = 0; page < 8; page++) {
		u32 entry = page == 4 ? 0 : page << 12 | 3;
		memcpy(ram + 0x7000 + page * 4, &entry, 4);
	}
	memcpy(ram + 0x6000, (const u32[]){0x7003}, 4);
	memcpy(ram + 0x200 + TABLE, (const u8[]){0x0f, 0, 0xf4, 0x4f, 0}, 5);
	memcpy(ram + 0x4ffc, (const u8[]){0xff, 0xff, 0, 0, 0, 0x9a, 0xcf, 0}, 8);
	memcpy(ram + 6 * 8, gate, sizeof(gate));
	u8 program[sizeof(code)];
	memcpy(program, code, sizeof(code));
	size_t at = interrupt ? 23 : 30;
	if (interrupt) {
		memcpy(program + at, ud, sizeof(ud));
	}
	CPUI386_State state = run(pc, program, at + 1 + interrupt, 14);
	u32 frame = interrupt ? 0x3ff0 : 0x3fe8;
	check(interrupt ? "interrupt to a code descriptor split over an absent page delivers page fault"
					: "far return to a code descriptor split over an absent page delivers page fault",
		  state.ip == 0x2000 && state.gpr[4] == frame && word(pc, frame) == 0 &&
			  word(pc, frame + 4) == START + at && word(pc, frame + 8) == CODE &&
			  state.cr2 == 0x4ffc);
}

static void alias(PC* pc) {
	const u8 interrupt[] = {0xbc, 0x10, 0x02, 0x00, 0x00, 0x0f, 0x0b};
	const u8 call[] = {0xbc, 0x10, 0x02, 0x00, 0x00, 0x9a,
					   0x00, 0x20, 0x00, 0x00, CODE, 0x00};
	prepare(pc, 0);
	CPUI386_State state = run(pc, interrupt, sizeof(interrupt), 6);
	check("interrupt frame over its own code descriptor enters the handler",
		  state.ip == 0x2000 && state.gpr[4] == 0x204 &&
			  word(pc, 0x204) == START + 5 && word(pc, 0x208) == CODE);
	prepare(pc, 0);
	state = run(pc, call, sizeof(call), 13);
	check("far call frame over its own code descriptor enters the target",
		  state.ip == 0x2000 && state.gpr[4] == 0x208 &&
			  word(pc, 0x208) == START + 12 && word(pc, 0x20c) == CODE);
}

static void evicted(PC* pc, bool iret) {
	const u8 setup[] = {0xb8, 0x01, 0x00, 0x00, 0x80, 0xbb, 0x00, 0x60, 0x00,
						0x00, 0x0f, 0x22, 0xdb, 0x0f, 0x22, 0xc0, 0x66, 0xb8,
						TABLE, 0x00, 0x0f, 0x00, 0xd0, 0x66, 0xb8, TASK, 0x00,
						0x0f, 0x00, 0xd8, 0xc7, 0x05, 0x00, 0x70, 0x00, 0x00,
						0x00, 0x00, 0x00, 0x00};
	const u8 retf[] = {0x6a, 0x0f, 0x68, 0x00, 0x48, 0x00, 0x00, 0x6a,
					   USER_CODE | 3, 0x68, 0x00, 0x28, 0x00, 0x00, 0xcb};
	const u8 ret[] = {0x6a, 0x0f, 0x68, 0x00, 0x48, 0x00, 0x00, 0x6a, 0x02, 0x6a,
					  USER_CODE | 3, 0x68, 0x00, 0x28, 0x00, 0x00, 0xcf};
	u8 code[sizeof(setup) + sizeof(ret)];
	memcpy(code, setup, sizeof(setup));
	memcpy(code + sizeof(setup), iret ? ret : retf, iret ? sizeof(ret) : sizeof(retf));
	char* ram = pc->phys_mem;
	prepare(pc, 0);
	for (u32 page = 0; page < 8; page++) {
		u32 entry = page << 12 | 7;
		memcpy(ram + 0x7000 + page * 4, &entry, 4);
	}
	memcpy(ram + 0x7800, (const u32[]){0x9007}, 4);
	memcpy(ram + 0x6000, (const u32[]){0x7007}, 4);
	memcpy(ram + 0x200 + TABLE, (const u8[]){0x0f, 0, 0, 0, 0x20}, 5);
	memcpy(ram + 0x9008, (const u8[]){0xff, 0xff, 0, 0, 0, 0xf2, 0xcf, 0}, 8);
	memcpy(ram + 0x2800, (const u8[]){0x36, 0xc7, 0x05, 0x00, 0x70, 0, 0, 7, 0, 0, 0, 0xf4}, 12);
	CPUI386_State state = run(pc, code, sizeof(setup) + (iret ? sizeof(ret) : sizeof(retf)), 13);
	check(iret ? "IRET to an outer ring after the descriptor page left the TLB loads the checked CS"
			   : "far return to an outer ring after the descriptor page left the TLB loads the checked CS",
		  state.ip == 0x2000 && word(pc, 0x3fec) == 0x280b &&
			  word(pc, 0x3ff0) == (USER_CODE | 3) && word(pc, 0x3ff8) == 0x4800 &&
			  word(pc, 0x3ffc) == 0x0f);
}

static const u8 pi[] = {0x18, 0x2d, 0x44, 0x54, 0xfb, 0x21, 0x09, 0x40};

static void coprocessor(PC* pc) {
	const u8 wrap[] = {0x66, 0xb8, FPU_DATA, 0x00, 0x8e, 0xd8, 0xdd, 0x05,
					   0xfc, 0xff, 0xff, 0xff, 0xdd, 0x1d, 0x00, 0x01,
					   0x00, 0x00, 0xf4};
	const u8 wrap16[] = {0x66, 0xb8, WORD_STACK, 0x00, 0x8e, 0xd8, 0x67,
						 0xdd, 0x06, 0xfc, 0xff, 0x67, 0xdd, 0x1e,
						 0x00, 0x51, 0xf4};
	const u8 overrun[] = {0x66, 0xb8, FPU_SHORT, 0x00, 0x8e,
						  0xd8, 0x67, 0xdd, 0x06, 0xfc, 0xff, 0xf4};
	const u8 exact[] = {0x66, 0xb8, SHORT_DATA, 0x00, 0x8e, 0xc0, 0xdf,
						0x2d, 0x00, 0x70, 0x00, 0x00, 0x26, 0xdf,
						0x3d, 0x14, 0x00, 0x00, 0x00};
	const u8 three[] = {0x66, 0xb8, FPU_EDGE, 0x00, 0x8e,
						0xd8, 0x67, 0xdd, 0x06, 0xfd, 0xff, 0xf4};
	const u8 keep[] = {0xdd, 0x1d, 0x00, 0x60, 0x00, 0x00, 0xf4};
	const u8 one[] = {0, 0, 0, 0, 0, 0, 0xf0, 0x3f};
	char* ram = pc->phys_mem;
	cpui386_enable_fpu(pc->cpu);
	prepare(pc, 0);
	memcpy(ram + 0x4ffc, pi, sizeof(pi));
	CPUI386_State state = run(pc, wrap, sizeof(wrap), 13);
	check("FPU operand that wraps the 32-bit offset loads",
		  state.ip != 0x2000 && !memcmp(ram + 0x5100, pi, sizeof(pi)));
	prepare(pc, 0);
	memcpy(ram + 0xfffc, pi, 4);
	memcpy(ram, pi + 4, 4);
	state = run(pc, wrap16, sizeof(wrap16), 13);
	check("FPU operand that wraps the 16-bit offset loads",
		  state.ip != 0x2000 && !memcmp(ram + 0x5100, pi, sizeof(pi)));
	prepare(pc, 0);
	state = run(pc, overrun, sizeof(overrun), 9);
	check("FPU operand with its middle past the limit delivers interrupt 9",
		  state.ip == 0x2000 && state.gpr[4] == 0x3ff4 &&
			  word(pc, 0x3ff8) == CODE);
	prepare(pc, 0);
	state = run(pc, three, sizeof(three), 9);
	check("FPU operand with three middle bytes past the limit delivers interrupt 9",
		  state.ip == 0x2000 && state.gpr[4] == 0x3ff4 &&
			  word(pc, 0x3ff8) == CODE);
	prepare(pc, 0);
	ram[0x7000] = 1;
	memcpy(ram + 0x2000, keep, sizeof(keep));
	state = run(pc, exact, sizeof(exact), 13);
	check("FISTP of an integer across the limit faults before it stores",
		  state.ip == 0x2006 && word(pc, 0x3ff0) == 0 &&
			  word(pc, 0x3ff4) == START + 12 && word(pc, 0x5014) == 0 &&
			  !memcmp(ram + 0x6000, one, sizeof(one)));
	cpui386_remove_fpu(pc->cpu);
}

static void rewritten(PC* pc) {
	const u8 code[] = {
		0xb8, 0x01,       0x00,           0x00, 0x80,           0xbb,
		0x00, 0x60,       0x00,           0x00, 0x0f,           0x22,
		0xdb, 0x0f,       0x22,           0xc0, 0x31,           0xc9,
		0xba, SHORT_DATA, 0x00,           0x00, 0x00,           0x8e,
		0xda, 0x8a,       0x0d,           0x00, 0x00,           0x00,
		0x00, 0x26,       0xc6,           0x05, SHORT_DATA + 3, 0x02,
		0x00, 0x00,       0x54,           0x8e, 0xda,           0x8a,
		0x2d, 0x00,       0x00,           0x00, 0x00,           0x26,
		0xc6, 0x05,       SHORT_DATA + 4, 0x02, 0x00,           0x00,
		0x01, 0x8e,       0xda,           0xa0, 0x00,           0x00,
		0x00, 0x00,       0x26,           0xc6, 0x05,           SHORT_DATA + 5,
		0x02, 0x00,       0x00,           0x12, 0x8e,           0xda,
		0xf4};
	char* ram = pc->phys_mem;
	prepare(pc, 0);
	for (u32 page = 0; page < 32; page++) {
		u32 entry = page << 12 | 3;
		memcpy(ram + 0x7000 + page * 4, &entry, 4);
	}
	memcpy(ram + 0x6000, (const u32[]){0x7003}, 4);
	ram[0x5000] = 0x11;
	ram[0x5400] = 0x22;
	ram[0x15400] = 0x33;
	CPUI386_State state = run(pc, code, sizeof(code), 11);
	check("a segment loaded again follows its rewritten descriptor",
		  (state.gpr[1] & 0xffff) == 0x2211 && (state.gpr[0] & 0xff) == 0x33);
	check(
		"a segment loaded again after its descriptor lost the present bit "
		"faults",
		state.ip == 0x2000 && word(pc, state.gpr[4]) == SHORT_DATA);
}

static void find_end(PC* pc, const char* name, u32 at, u32 left, u8 end,
					 u32 found, bool limit) {
	u8 code[] = {0xba, 0,   0,    0,    0,    0xb8, 0,    0,
				 0,    0,   0x42, 0x48, 0x74, 0x08, 0x80, 0x7a,
				 0xff, end, 0x75, 0xf6, 0x9c, 0xf4, 0xf4};
	memcpy(code + 1, &at, 4);
	memcpy(code + 6, &left, 4);
	CPUI386_State state = run(pc, code, sizeof(code), 13);
	cpui386_step(pc->cpu, 20000);
	cpui386_get_state(pc->cpu, &state);
	check(name, state.gpr[2] == found + 1 &&
					state.gpr[0] == left - (found + 1 - at) &&
					state.ip == START + (limit ? 22 : 21) &&
					(limit || (word(pc, 0x3ffc) & 0x8d5) == 0x44));
}

static void find_ends(PC* pc) {
	char* ram = pc->phys_mem;
	prepare(pc, 0);
	memset(ram + 0x5f80, 'a', 0x180);
	ram[0x6040] = 0;
	ram[0x6080] = 1;
	find_end(pc, "string end on the next page", 0x5f80, 0x400, 0, 0x6040,
			 false);
	find_end(pc, "string longer than its limit", 0x5f80, 0xa0, 0, 0x601f, true);
	find_end(pc, "string ended by another byte", 0x5f80, 0x400, 1, 0x6080,
			 false);
}

static void copy_key(PC* pc, const char* name, const char* line, u16 left,
					 int taken, int key, int exit, u8 comment) {
	enum { LOOP = 0x1200, FRAME = 0x4800, FROM = 0x4ff8, TO = 0x5100 };
	const u8 code[] = {0xb8, 0x01,  0x00, 0x00, 0x80,     0xbb,
					   0x00, 0x60,  0x00, 0x00, 0x0f,     0x22,
					   0xdb, 0x0f,  0x22, 0xc0, 0x66,     0xb8,
					   DATA, 0x00,  0x8e, 0xc0, 0xbd,     0x00,
					   0x48, 0x00,  0x00, 0xbf, (u8)left, (u8)(left >> 8),
					   0x00, 0x00,  0xea, 0x00, 0x12,     0x00,
					   0x00, TABLE, 0x00};
	u8 loop[] = {0x8e, 0x46, 0xf4, 0x8b, 0x5e, 0xf6, 0x26, 0x8a, 0x07, 0x88,
				 0x46, 0xff, 0xff, 0x46, 0xf6, 0x4f, 0x3c, 0x3b, 0x75, 0x09,
				 0x83, 0x7e, 0xec, 0x00, 0x75, 0x03, 0xe9, 0x84, 0x00, 0x8a,
				 0x46, 0xff, 0x8b, 0x5e, 0xf0, 0x26, 0x88, 0x07, 0xff, 0x46,
				 0xf0, 0x3c, 0x3d, 0x74, 0x1f, 0x0b, 0xff, 0x74, 0x04, 0x3c,
				 0x0a, 0x75, 0x03, 0xe9, 0x86, 0x00, 0x3c, 0x20, 0x74, 0x0a,
				 0x3c, 0x09, 0x74, 0x06, 0x8b, 0x46, 0xf0, 0x89, 0x46, 0xfc,
				 0x0b, 0xff, 0x75, 0xb6, 0xf4};
	const bool stop = exit == 0xa1;
	const u16 frame[] = {!stop, 0, TO, 0, DATA, FROM, 0, 0, 0xaaaa, 0};
	char* ram = pc->phys_mem;
	loop[17] = comment;
	prepare(pc, 0);
	memcpy(ram + 0x200 + TABLE, (const u8[]){0xff, 0xff, 0, 0, 0, 0x9a, 0, 0},
		   8);
	for (u32 page = 0; page < 8; page++) {
		u32 entry = page << 12 | 3;
		memcpy(ram + 0x7000 + page * 4, &entry, 4);
	}
	memcpy(ram + 0x6000, (const u32[]){0x7003}, 4);
	memset(ram + LOOP, 0xf4, 0x100);
	memcpy(ram + LOOP, loop, sizeof(loop));
	memcpy(ram + FRAME - 0x14, frame, sizeof(frame));
	memset(ram + TO, 0x55, 64);
	memcpy(ram + FROM, line, strlen(line));
	CPUI386_State state = run(pc, code, sizeof(code), 13);
	cpui386_step(pc->cpu, 20000);
	cpui386_get_state(pc->cpu, &state);
	u16 after[10];
	memcpy(after, ram + FRAME - 0x14, sizeof(after));
	check(name,
		  state.ip == (u32)LOOP + exit && after[2] == TO + taken &&
			  after[5] == FROM + taken + stop && after[8] == TO + key &&
			  (u16)state.gpr[7] == left - taken - stop &&
			  (u16)state.gpr[3] == (stop ? FROM + taken : TO + taken - 1) &&
			  !memcmp(ram + TO, line, taken) && ram[TO + taken] == 0x55);
}

static void copy_keys(PC* pc) {
	copy_key(pc, "profile key up to its =", "  Key name\t =value", 0x300, 13,
			 10, 0x4c, ';');
	copy_key(pc, "profile line without =", "a long line\nnext", 0x300, 12, 11,
			 0xbe, ';');
	copy_key(pc, "profile key at the end of its buffer", "abcdefghijklmnop", 10,
			 10, 9, 0xbe, ';');
	copy_key(pc, "profile key with ; in it", "ab;cd=e", 0x300, 6, 5, 0x4c, ';');
	copy_key(pc, "profile line up to its comment", "abcd ;e=f", 0x300, 5, 4,
			 0xa1, ';');
	copy_key(pc, "profile key read by other code", "abc=de", 0x300, 4, 3, 0x4c,
			 '#');
}

int main(void) {
	PC pc = {.phys_mem = bigmalloc(0x100000)};
	CPU_CB* cb;
	pc.cpu = cpui386_new(3, pc.phys_mem, 0x100000, &cb);
	cb->pic_read_irq = irq;
	roms(&pc);
	fault(&pc, "invalid opcode delivers general protection",
		  (const u8[]){0x0f, 0x0b}, 2, 13, 0x33);
	fault(&pc, "IRQ 8 delivers general protection", (const u8[]){0xf4}, 1, 13,
		  0x43);
	fault(&pc, "divide error delivers double fault", (const u8[]){0xf7, 0xf0},
		  2, 8, 0);
	fault(&pc, "divide gate page fault delivered serially",
		  (const u8[]){0xf7, 0xf1}, 2, 14, 0);
	supervisor_write(&pc);
	fault(&pc, "failed double fault stops CPU", (const u8[]){0xf7, 0xf0}, 2, 0,
		  0);
	const u8 enter[] = {0xc8, 0, 1, 0, 0xf4};
	const u8 call[] = {0x9a, 0, 0, 0, 0, BUSY_TSS, 0, 0xf4};
	fault(&pc, "ENTER final byte exceeds SS", enter, sizeof(enter), 12, 0);
	fault(&pc, "CALL busy absent TSS raises GP", call, sizeof(call), 13, BUSY_TSS);
	fault(&pc, "far call to a descriptor table delivers general protection",
		  (const u8[]){0x9a, 0, 0, 0, 0, TABLE, 0}, 7, 13, TABLE);
	fault(&pc, "far call to an absent descriptor table delivers general protection",
		  (const u8[]){0x9a, 0, 0, 0, 0, ABSENT, 0}, 7, 13, ABSENT);
	fault(&pc, "far jump to a descriptor table delivers general protection",
		  (const u8[]){0xea, 0, 0, 0, 0, TABLE, 0}, 7, 13, TABLE);
	stack(&pc);
	strings(&pc);
	rings(&pc);
	operands(&pc);
	coprocessor(&pc);
	overrun(&pc);
	linear_wrap(&pc);
	split(&pc, true);
	split(&pc, false);
	evicted(&pc, false);
	evicted(&pc, true);
	alias(&pc);
	rewritten(&pc);
	find_ends(&pc);
	copy_keys(&pc);
	cpui386_delete(pc.cpu);
	free(pc.phys_mem);
	return failures != 0;
}
