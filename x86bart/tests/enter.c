#include <stdio.h>

#include "fast/fast.c"
#undef fast_exec

enum { RAM = 0x200000, DIRECTORY = 0x2000, TABLE = 0x4000, MAPPED = 0x67 };
enum { CS = 0xffff, SEGMENT = 0x2000, SHIFT = CS - SEGMENT, BASE = CS << 4 };
enum {
	LONG = 0x100100,
	SHORT = 0x100200,
	FAR = 0x102000,
	CHAINED = 0x103000,
	LAST = 0x103040,
	LOW = LONG - (SHIFT << 4)
};

#define PLACE(at) ((at) - (SHIFT << 4))
#define KEY(at) (SEGMENT << 16 | ((at) - BASE))

static u8 memory[RAM], image[LAST - LONG];
static CPUI386* cpu;
static const AotRange ranges[] = {{PLACE(LONG), PLACE(LONG + 0x20), 3},
								  {PLACE(SHORT), PLACE(SHORT + 3), 0},
								  {PLACE(CHAINED), PLACE(CHAINED + 0x10), 0},
								  {PLACE(FAR), PLACE(FAR + 0x10), 0}};
static const u16 segments[] = {SEGMENT, SEGMENT, SEGMENT};
static const u32 relocations[] = {0x7fffffffu};
static AotEntry hash[4];
static int chained, calls;

static u32 run_long(AotState* s, u32 label) {
	s->steps--;
	s->eip = CHAINED - BASE;
	s->next = 2 << 16 | 1;
	return AOT_CHAIN;
}

static u32 run_next(AotState* s, u32 label) {
	chained++;
	s->steps = 0;
	return AOT_LEAVE;
}

enum { POPF = 0x9d, INT = 0xcd, IRET = 0xcf, STI = 0xfb };
enum { MODULE_MACROS, KERNEL_MACROS };
static u8 native_opcode;
static bool macros;
static u32 run_kernel(AotState* s, u32 label);

static u32 run_native(AotState* s, u32 label) {
	if (macros == KERNEL_MACROS) {
		return run_kernel(s, label);
	}
	LOAD();
	calls++;
	switch (native_opcode) {
		case POPF:
			NATIVE_POPF(eip + 1);
			JUMP_OUT(eip + 1);
		case INT:
			NATIVE_INT(memory[cs_base + eip + 1], eip, eip + 2);
		case IRET:
			NATIVE_IRET(eip);
		default:
			NATIVE_STI(eip);
			JUMP_OUT(eip + 1);
	}
	WRITE_BACK_AND_RETURN();
}

#include "kernel-gen.h"

static u32 run_kernel(AotState* s, u32 label) {
	LOAD();
	calls++;
	switch (native_opcode) {
		case POPF:
			NATIVE_POPF(eip + 1);
			JUMP_OUT(eip + 1);
		case IRET:
			NATIVE_IRET(eip);
		default:
			NATIVE_STI(eip);
			JUMP_OUT(eip + 1);
	}
	WRITE_BACK_AND_RETURN();
}

static AotFn* const functions[] = {run_long, run_native, run_next};
static Bart module = {.lo = LOW,
					  .hi = LOW + sizeof image,
					  .functions = 3,
					  .fn = functions,
					  .slots = 4,
					  .shift = 30,
					  .hash = hash,
					  .range = ranges,
					  .segs = segments,
					  .reloc = relocations,
					  .image = image};

static int differs(const char* what, int got, int wanted) {
	if (got == wanted) {
		return 0;
	}
	printf("%s: %d, expected %d\n", what, got, wanted);
	return 1;
}

static bool enters(u32 at) {
	aot_code_check_epoch++;
	return aot_validated_entry(cpu, CS, at - BASE) != NULL;
}

static void add_entry(u32 at, u16 function) {
	u32 k = (KEY(at) * 0x9E3779B1u) >> module.shift;
	while (hash[k].key) {
		k = (k + 1) & 3;
	}
	hash[k] = (AotEntry){KEY(at), function, 1};
}

static int chains(void) {
	aot_code_check_epoch++;
	chained = 0;
	cpu->next_ip = LONG - BASE;
	aot_exec_module(cpu, 5);
	return chained;
}

static int flags_differ(u8 code, u32 flags, u16 popped) {
	enum { STACK = 0x10100, HANDLER = 0x300, VECTOR = 0x40 };
	native_opcode = image[SHORT - LONG] = memory[SHORT] = code;
	image[SHORT + 1 - LONG] = memory[SHORT + 1] = code == INT ? VECTOR : 0x90;
	image[SHORT + 2 - LONG] = memory[SHORT + 2] = 0x90;
	AOT_M16(memory + STACK) = code == POPF ? popped : 0;
	AOT_M16(memory + STACK + 2) = HANDLER;
	AOT_M16(memory + STACK + 4) = popped;
	AOT_M32(memory + VECTOR * 4) = HANDLER << 16;
	cpu->flags = flags;
	cpu->cc.mask = 0;
	cpu->next_ip = SHORT - BASE;
	REGi(4) = STACK & 0xffff;
	static CPUI386 before, wanted;
	before = *cpu;
	fast_exec(cpu, 1);
	refresh_flags(cpu);
	wanted = *cpu;
	u16 pushed = AOT_M16(memory + STACK - 2);
	*cpu = before;
	aot_code_check_epoch++;
	calls = 0;
	aot_exec_module(cpu, 1);
	refresh_flags(cpu);
	bool same = calls == 1 && cpu->flags == wanted.flags &&
				REGi(4) == wanted.gprx[4].r32 &&
				(code == STI || cpu->next_ip == wanted.next_ip) &&
				cpu->seg[SEG_CS].sel == wanted.seg[SEG_CS].sel &&
				(code != INT || AOT_M16(memory + STACK - 2) == pushed);
	if (!same) {
		printf(
			"%02x from flags %x with %x on the stack: %d calls, flags %x, "
			"expected %x\n",
			code, flags, popped, calls, cpu->flags, wanted.flags);
	}
	*cpu = before;
	return !same;
}

static int count_flag_mismatches(const u8* codes, u32 count, u32 mode) {
	int bad = 0;
	for (u32 k = 0; k < count; k++) {
		for (u32 bits = 0; bits < 64; bits++) {
			u32 popped = (bits & 1) << 9 | (bits >> 1 & 7) << 12 |
						 (bits & 16 ? 0x8d5 : 0) | (bits & 32 ? 0x400 : 0);
			bad += flags_differ(codes[k], mode | 0x2, popped | 2) +
				   flags_differ(codes[k], mode | 0xed7, popped);
		}
	}
	cpu->flags = mode | 2;
	return bad;
}

static void map(u32 page, u32 entry) {
	AOT_M32(memory + TABLE + page * 4) = entry;
	tlb_clear(cpu);
	ftlb_flush(cpu);
}

static int without_stack(u8 code) {
	enum { SS_VALUE = 0xd000, PAGE = SS_VALUE >> 8, SP = 0x100 };
	native_opcode = image[SHORT - LONG] = memory[SHORT] = code;
	map(PAGE, 0);
	set_seg(cpu, SEG_SS, SS_VALUE);
	REGi(4) = SP;
	cpu->next_ip = SHORT - BASE;
	static CPUI386 before;
	before = *cpu;
	int same = 0;
	uword ip[2], cr2[2], sp[2];
	int no[2];
	for (int k = 0; k < 2; k++) {
		*cpu = before;
		aot_code_check_epoch++;
		calls = 0;
		bool ran = k ? aot_exec_module(cpu, 1) : fast_exec(cpu, 1);
		same += !ran && calls == k;
		ip[k] = cpu->ip, cr2[k] = cpu->cr2, no[k] = cpu->excno, sp[k] = REGi(4);
	}
	*cpu = before;
	set_seg(cpu, SEG_SS, 0x1000);
	map(PAGE, PAGE << 12 | MAPPED);
	if (same == 2 && ip[0] == ip[1] && cr2[0] == cr2[1] && no[0] == no[1] &&
		sp[0] == sp[1]) {
		return 0;
	}
	printf(
		"%02x without a stack page: IP %x, address %x, exception %d, "
		"expected %x, %x, %d\n",
		code, ip[1], cr2[1], no[1], ip[0], cr2[0], no[0]);
	return 1;
}

static void setup(void) {
	for (u32 k = 0; k < sizeof image; k++) {
		image[k] = k * 7 + 1;
	}
	image[SHORT - LONG] = 0xb8;
	image[CHAINED - LONG] = 0xeb, image[CHAINED - LONG + 1] = 0xfe;
	memory[0x3000] = 0xeb, memory[0x3001] = 0xfe;
	memcpy(memory + LONG, image, sizeof image);
	add_entry(LONG, 0);
	add_entry(SHORT, 1);
	add_entry(CHAINED, 2);
	aot_module_found = true;
	static Candidate active;
	bart = &module;
	bart_active = &active;
	aot_s.rs = SHIFT;
	bart_watch_lo = LONG;
	bart_watch_hi = LAST;
	cpui386_reset(cpu);
	for (int k = 0; k < 6; k++) {
		set_seg(cpu, k, k == SEG_CS ? CS : 0x1000);
	}
	cpu->flags = 2;
	cpu->cc.mask = 0;
}

static int without_paging(void) {
	int bad = differs("real mode", aot_mode_allows_native(cpu), 1) +
			  differs("a long function", enters(LONG), 1);
	bad += differs("a short function", enters(SHORT), 1) +
		   differs("a jump to the next function", chains(), 1);
	memory[FAR + 4] ^= 1;
	bad += differs("a change in the second range", enters(LONG), 0);
	memory[FAR + 4] ^= 1;
	cpui386_set_rom_hole(cpu, FAR, FAR + 0x1000);
	bad += differs("a ROM in the second range", enters(LONG), 0) +
		   differs("no ROM in the short function", enters(SHORT), 1);
	cpui386_set_rom_hole(cpu, 0, 0);
	cpu->flags |= TF;
	bad += differs("a single step", enters(LONG), 0);
	cpu->flags &= ~TF;
	bad += differs("a long function again", enters(LONG), 1);
	static const u8 codes[] = {POPF, INT, IRET, STI};
	bad += count_flag_mismatches(codes, 4, 0) + count_flag_mismatches(codes, 4, 0x7000);
	cpu->flags = 2;
	return bad;
}

static int with_paging(void) {
	AOT_M32(memory + DIRECTORY) = TABLE | 0x27;
	for (u32 page = 0; page < 1024; page++) {
		map(page, page << 12 | MAPPED);
	}
	cpu->cr3 = DIRECTORY;
	cpu->cr0 = CR0_PG | 1;
	cpu->cpl = 3;
	cpu->flags = VM | 0x3002;
	int bad = differs("V86", aot_mode_allows_native(cpu), 1) +
			  differs("a long function in V86", enters(LONG), 1);
	for (u32 level = 0; level < 3; level++) {
		cpu->flags = VM | 2 | level << 12;
		bad += differs("an IOPL below 3", aot_mode_allows_native(cpu), 0);
	}
	cpu->flags = 0x3002;
	bad += differs("protected mode", aot_mode_allows_native(cpu), 0);
	cpu->flags = VM | 0x3002;
	map(0x50, 0x60000 | MAPPED);
	bad += differs("a remapped low page", aot_mode_allows_native(cpu), 0);
	map(0x50, 0x50000 | (MAPPED & ~2));
	bad += differs("a low page without writes", aot_mode_allows_native(cpu), 0);
	map(0x50, 0x50000 | (MAPPED & ~0x40));
	bad += differs("a low page not written yet", aot_mode_allows_native(cpu), 0);
	AOT_M32(memory + TABLE + 0x50 * 4) |= 0x40;
	vm_exits++;
	bad += differs("the page written, after an exit", aot_mode_allows_native(cpu), 1);
	static const u8 codes[] = {POPF, IRET, STI};
	for (int k = MODULE_MACROS; k <= KERNEL_MACROS; k++) {
		macros = k;
		bad +=
			count_flag_mismatches(codes, 3, VM | 0x3000) + count_flag_mismatches(codes, 3, VM | 0x7000);
	}
	macros = MODULE_MACROS;
	cpu->flags = VM | 0x3002;
	cpu->next_ip = SHORT - BASE;
	aot_import(cpu);
	native_opcode = INT;
	aot_s.idt0 = true;
	aot_s.steps = 5;
	bad += differs("INT in V86 leaves to the interpreter",
				   run_native(&aot_s, 0) == AOT_INTERP &&
					   aot_s.eip == SHORT - BASE && aot_s.steps == 5,
				   1);
	unsigned long long checks = aot_map_checks;
	for (int k = 0; k < 1000; k++) {
		vm_exits++, aot_mode_allows_native(cpu);
	}
	bad += differs("checks of an accepted map in 1000 exits",
				   (int)(aot_map_checks - checks), 0);
	bad += without_stack(POPF) + without_stack(IRET);
	for (u32 page = 0x100; page < 0x110; page++) {
		map(page, (page - 0x100) << 12 | MAPPED);
	}
	bad += differs("low memory with A20 off", aot_mode_allows_native(cpu), 1) +
		   differs("a long function with A20 off", enters(LONG), 0);
	bad += differs("a short function with A20 off", enters(SHORT), 0);
	for (u32 page = 0x100; page < 0x110; page++) {
		map(page, page << 12 | MAPPED);
	}
	map(FAR >> 12, (FAR & 0xfffff) | MAPPED);
	bad += differs("a remapped page in the second range", enters(LONG), 0);
	map(FAR >> 12, FAR | (MAPPED & ~0x20));
	bad += differs("a page not read yet in the second range", enters(LONG), 0);
	map(FAR >> 12, FAR | MAPPED);
	bad += differs("a long function with A20 on", enters(LONG), 1) +
		   differs("a jump in V86", chains(), 1);
	map(CHAINED >> 12, (CHAINED & 0xfffff) | MAPPED);
	return bad + differs("a jump to a remapped page", chains(), 0);
}

int main(void) {
	cpu = cpui386_new(3, (char*)memory, RAM, NULL);
	setup();
	int bad = without_paging() + with_paging();
	printf("entries: %d wrong\n", bad);
	return bad != 0;
}
