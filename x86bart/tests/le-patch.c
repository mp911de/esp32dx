#include "clets-test.h"
#include "fast/fast.c"

enum {
	RAM = 0x110000,
	DIRECTORY = 0x1000,
	TABLE = 0x2000,
	USER = 0x4000,
	STACK = 0x5000,
	DATA = 0x6000,
	STUB = 0x7000,
	REAL = 0x7800,
	BASE = 0x8fb0,
	PATCHED = 0x0e,
	ACROSS = 0x48,
	FAR = 0x60,
	CALLED = 0x70,
	TARGET = 0x74,
	STEPS = 100,
	ACROSS_PAGE = 0x9000,
};

static const u8 driver[TARGET + 4] = {
	0x85, 0xd2, 0x0f, 0x84, FAR - 8, 0,
	0,    0,    0xb9, 2,    0,       0,
	0,    0xbb, 0x22, 0x22, 0x22,    0x22,
	0xc7, 0x06, 0x33, 0x33, 0x33,    0x33,
	0x49, 0x75, 0xf2, 0x83, 0xfa,    2,
	0x74, ACROSS - 0x20,    0xeb,    0xfe,
	[ACROSS] = 0xbb, 0x55, 0x55,     0x55,    0x55,
	0xbb, 0x66, 0x66, 0x66, 0x66,    0xeb, 0xfe, [FAR] = 0xbb,
	0x44, 0x44, 0x44, 0x44, 0xe8,    CALLED - FAR - 10,
	0,    0,    0,    0xeb, 0xfe,    [CALLED] = 0xc3,
};
static const u8 stub[] = {0xe9, (u8)(BASE - STUB - 5), (BASE - STUB - 5) >> 8,
						  0, 0};
static const u8 user[] = {0xeb,      0xfe, 0x8b, 0x1d, 0,
						  DATA >> 8, 0,    0,    0xeb, 0xfe};
static const u8 real[] = {0xc7, 0x05, 0x55, 0x55, 0xeb, 0xfe};

enum { GAP_SEGMENT = 0xd0ee, GAP_LOOP = 0x10b, GAP_FROM = 0x10f, GAP_TO = 0x120, GAP_END = 0x126, GAP_SUM = 940, HANDLER = 0x600 };

static const u8 gap[GAP_END - 0xfe] = {
	0x31, 0xc0, 0x31, 0xd2, 0x31, 0xf6, 0x31, 0xff, 0xb9, 0x28, 0x00,
	0x01, 0xcb, 0xeb, GAP_TO - GAP_FROM,
	[GAP_TO - 0x100] = 0x83, 0xc3, 0x03, 0x49, 0x75, 0xe5, 0xeb, 0xfe,
};

static u8 memory[RAM];
static CPUI386* cpu;

enum paging { PAGING_OFF, PAGING_ON };
enum ring { RING_0 = 0, RING_3 = 3 };

static void write_driver(void) {
	const LeStart start = {
		.header =
			{
				.signature = {'L', 'E'},
				.cpu = 3,
				.pages = 1,
				.page_size = 4096,
				.last_page_size = sizeof driver,
				.object_table_at = offsetof(LeStart, object),
				.objects = 1,
				.page_map_at = offsetof(LeStart, page_map),
				.fixup_pages_at = offsetof(LeStart, fixup_page),
				.fixup_records_at = offsetof(LeStart, record),
				.pages_at = sizeof start,
			},
		.object = {.size = sizeof driver,
				   .flags = LE_READABLE | LE_EXECUTABLE | LE_32BIT,
				   .first_page = 1,
				   .pages = 1},
		.page_map = {0, 0, 1, 0},
		.fixup_page = {0, sizeof start.record},
		.record = {7, 0, TARGET, 0, 1, 0, 0},
	};
	add_bytes("driver.386", &start, sizeof start);
	add_bytes("driver.386", driver, sizeof driver);
}

static void set_segments(enum paging paging, enum ring ring) {
	const bool on = paging == PAGING_ON;
	cpu->cpl = ring;
	cpu->code16 = !on;
	cpu->sp_mask = on ? 0xffffffff : 0xffff;
	for (int i = 0; i < 6; i++) {
		struct I386Segment* s = &cpu->seg[i];
		s->sel = on ? (i == SEG_CS ? 0x28 : 0x30) + 0x10 * !!ring + ring : 0;
		s->base = 0;
		s->limit = on ? 0xffffffff : 0xffff;
		s->flags = SEG_VALID | (on ? 0x4000 : 0) |
				   (on && i == SEG_CS ? 0x9b : 0x93) | ring << 5;
		seg_bounds(cpu, i);
	}
	direct_bounds(cpu);
	seg_changes++;
}

static void set_paging(enum paging paging) {
	cpu->cr0 = paging == PAGING_ON ? CR0_PG | 1 : 0;
	cpu->flags = 2;
	set_segments(paging, RING_0);
	tlb_clear(cpu);
}

static void run_at(u32 ip) {
	cpu->next_ip = ip;
	cpu->cc.mask = 0;
	if (!aot_exec(cpu, STEPS)) {
		fail("exception %d at %x", cpu->excno, cpu->ip);
	}
}

static void patch_itself(void) {
	cpu->gprx[6].r32 = BASE + PATCHED;
	run_at(BASE);
}

static void patch_without_paging(void) {
	cpu->cr0 = 1;
	tlb_clear(cpu);
	patch_itself();
}

static void store_without_paging(void) {
	run_at(BASE);
	set_paging(PAGING_OFF);
	cpu->gprx[7].r32 = BASE + PATCHED;
	run_at(REAL);
	set_paging(PAGING_ON);
	run_at(BASE);
}

static void jump_from_another_page(void) { run_at(STUB); }

static void jump_to_another_page(void) {
	cpu->gprx[2].r32 = 0;
	run_at(STUB);
}

static void interrupt_ring_3(void) {
	run_at(BASE);
	set_segments(PAGING_ON, RING_3);
	run_at(USER);
	set_segments(PAGING_ON, RING_0);
	run_at(BASE);
	set_segments(PAGING_ON, RING_3);
	cpu->next_ip = USER + 2;
	if (!aot_exec(cpu, STEPS) && (cpu->excno != EX_PF || cpu->cr2 != DATA)) {
		fail("exception %d at %x", cpu->excno, cpu->ip);
	}
}

static void open_to_ring_3(u32 last) {
	for (u32 page = STACK >> 12; page <= last >> 12; page++) {
		AOT_M32(memory + TABLE + page * 4) |= 4;
	}
	tlb_clear(cpu);
}

static void run_ring_3(void) {
	open_to_ring_3(BASE + sizeof driver);
	set_segments(PAGING_ON, RING_3);
	run_at(BASE);
}

static void supervisor_page_from_ring_3(void) {
	run_at(BASE);
	set_segments(PAGING_ON, RING_3);
	cpu->gprx[3].r32 = 0;
	cpu->next_ip = BASE;
	if (aot_exec(cpu, STEPS) || cpu->excno != EX_PF || cpu->cr2 != BASE) {
		cpu->gprx[3].r32 = ~0u;
	}
}

static void run_across(void) {
	for (int i = 0; i < 3; i++) {
		cpu->gprx[2].r32 = 2;
		run_at(BASE);
	}
}

static void fault_across(void) {
	cpu->gprx[2].r32 = 2;
	cpu->gprx[3].r32 = 0;
	cpu->next_ip = BASE;
	if (aot_exec(cpu, STEPS) || cpu->excno != EX_PF || cpu->cr2 != ACROSS_PAGE) {
		cpu->gprx[3].r32 = ~0u;
	}
}

static void run_into_supervisor_page(void) {
	open_to_ring_3(BASE);
	run_across();
	set_segments(PAGING_ON, RING_3);
	fault_across();
}

static void lose_page(u32 entry) {
	open_to_ring_3(ACROSS_PAGE);
	set_segments(PAGING_ON, RING_3);
	run_across();
	AOT_M32(memory + TABLE + (ACROSS_PAGE >> 12) * 4) = entry;
	tlb_clear(cpu);
	fault_across();
}

static void page_becomes_supervisor(void) { lose_page(ACROSS_PAGE | 3); }

static void page_goes(void) { lose_page(0); }

static const struct {
	const char* name;
	void (*run)(void);
	u32 ebx;
} checks[] = {
	{"loop that patches itself", patch_itself, 0x33333333},
	{"loop that patches itself without paging", patch_without_paging,
	 0x33333333},
	{"store with paging off", store_without_paging, 0x22225555},
	{"jump from another page", jump_from_another_page, 0x22222222},
	{"jump to another page", jump_to_another_page, 0x44444444},
	{"interrupt from ring 3", interrupt_ring_3, 0x22222222},
	{"user page from ring 3", run_ring_3, 0x22222222},
	{"supervisor page from ring 3", supervisor_page_from_ring_3, 0},
	{"function that runs on into a supervisor page", run_into_supervisor_page, 0x55555555},
	{"page that becomes a supervisor page", page_becomes_supervisor, 0x55555555},
	{"page that goes", page_goes, 0x55555555},
};

static struct {
	u32 ebx;
	u8 memory[RAM];
} interpreted[sizeof checks / sizeof *checks];

static void reset_guest(void) {
	memset(memory, 0, sizeof memory);
	AOT_M32(memory + DIRECTORY) = TABLE | 7;
	for (u32 page = 0; page < 1024; page++) {
		AOT_M32(memory + TABLE + page * 4) =
			page << 12 | (page == USER >> 12 ? 7 : 3);
	}
	memcpy(memory + BASE, driver, sizeof driver);
	memcpy(memory + USER, user, sizeof user);
	memcpy(memory + STUB, stub, sizeof stub);
	memcpy(memory + REAL, real, sizeof real);
	cpui386_reset(cpu);
	atomic_store(&bart_pending, false);
	cpu->cr3 = DIRECTORY;
	set_paging(PAGING_ON);
	memset(cpu->gprx, 0, sizeof cpu->gprx);
	cpu->gprx[2].r32 = 1;
	cpu->gprx[4].r32 = STACK;
	cpu->gprx[6].r32 = DATA;
	cpu->cycle += PROGRAM_AGAIN;
	bart_note_write(0, RAM);
	aot_code_check_epoch++;
}

static void interpret(int i) {
	reset_guest();
	checks[i].run();
	interpreted[i].ebx = cpu->gprx[3].r32;
	memcpy(interpreted[i].memory, memory, RAM);
}

static void load(void) {
	program_read_cycles = 0;
	program_scan();
	for (int i = 0; i < 64 && !bart_calls; i++) {
		reset_guest();
		patch_itself();
	}
	if (!bart_calls) {
		fail("driver.bart does not load");
	}
}

static int check(int i) {
	const u32 want = interpreted[i].ebx;
	const u8* const kept = interpreted[i].memory;
	reset_guest();
	const uint64_t before = insns_native;
	checks[i].run();
	const u32 ebx = cpu->gprx[3].r32;
	const u32 translated = insns_native - before;
	u32 at = 0;
	while (at < RAM && memory[at] == kept[at]) {
		at++;
	}
	const bool good =
		want == checks[i].ebx && ebx == want && at == RAM && translated;
	printf("%s: %s, EBX %08x, interpreted %08x, %u translated", checks[i].name,
		   good ? "ok" : "wrong", ebx, want, translated);
	if (at < RAM) {
		printf(", RAM differs at %x: %02x, interpreted %02x", at, memory[at],
			   kept[at]);
	}
	putchar('\n');
	return !good;
}

static u32 run_gap(u32 flags) {
	const uint64_t before = insns_native;
	set_segments(PAGING_OFF, RING_0);
	for (int i = 0; i < 6; i++) set_seg(cpu, i, GAP_SEGMENT);
	cpu->gprx[3].r32 = 0;
	cpu->gprx[4].r32 = 0x800;
	cpu->flags = 2 | flags;
	cpu->cc.mask = 0;
	cpu->next_ip = 0x100;
	for (int i = 0; i < 1000 && cpu->next_ip != GAP_END; i++) cpui386_step(cpu, STEPS);
	cpu->flags = 2;
	if (cpu->next_ip != GAP_END || cpu->gprx[3].r16 != GAP_SUM) fail("the loop with a gap ends at %x with BX %x", cpu->next_ip, cpu->gprx[3].r16);
	return insns_native - before;
}

static bool gap_ready(void) {
	u32 bank, function;
	cpu->next_ip = GAP_LOOP;
	if (!program_owns(cpu) || !bartfile_dos_entry(&program->file, program_key(GAP_SEGMENT, GAP_LOOP), &bank, &function)) fail("gap.bart has no loop");
	return program_ready(cpu, function, GAP_LOOP);
}

static int check_gap(void) {
	const u32 base = GAP_SEGMENT * 16;
	int bad = 0;
	reset_guest();
	set_paging(PAGING_OFF);
	memcpy(memory + base + 0x100, gap, sizeof gap);
	AOT_M32(memory + 4) = HANDLER;
	memory[HANDLER] = 0xcf;
	bart_note_write(0, RAM);
	for (int i = 0; i < 64 && !run_gap(0); i++) cpu->cycle += PROGRAM_AGAIN;
	if (!run_gap(0)) fail("gap.bart does not run");
	for (u32 at = GAP_LOOP; at < GAP_END; at++) {
		const bool code = at < GAP_FROM || at >= GAP_TO;
		aot_cpu = cpu;
		if (!gap_ready() || aot_patches(cpu, base + at, 1) != code || aot_code_repeat(1, base, at, 1, 1) != code) printf("joined function: a store to byte %x %s\n", at, code ? "is missed" : "is refused beside its code"), bad++;
		memory[base + at] ^= 1;
		bart_note_write(base + at, 1);
		if (!code) program_clear();
		const bool ready = gap_ready();
		memory[base + at] ^= 1;
		bart_note_write(base + at, 1);
		if (ready != code && gap_ready()) continue;
		printf("joined function: changed byte %x %s\n", at, code ? "is missed" : "is not its code, but it turns stale");
		bad++;
	}
	const u32 page = (base + GAP_TO) & ~4095u;
	cpui386_set_rom_hole(cpu, page, page + 4096);
	const bool hole = gap_ready();
	cpui386_set_rom_hole(cpu, 0, 0);
	if (hole || !gap_ready()) printf("a ROM hole in the second range: %s\n", hole ? "is missed" : "stays after it is gone"), bad++;
	const u32 stepped = run_gap(TF);
	if (stepped) printf("a single step runs %u translated instructions\n", stepped), bad++;
	printf("joined function: %s, %d wrong\n", bad ? "wrong" : "ok", bad);
	return bad;
}

int main(int argc, char** argv) {
	if (argc != 5) {
		fail("Usage: le-patch CLETS QGEN LISA FRINC");
	}
	enter_work();
	cpu = cpui386_new(3, (char*)memory, RAM, NULL);
	const int count = sizeof checks / sizeof *checks;
	for (int i = 0; i < count; i++) {
		interpret(i);
	}
	if (insns_native) {
		fail("the reference runs translated");
	}
	write_driver();
	run(0, (char*[]){argv[1], "--format", "le", "driver.386", NULL});
	run(0, (char*[]){argv[2], "driver.386.cle", "-o", "p.ir", NULL});
	run(0, (char*[]){argv[3], "--tier", "none", "p.ir", "-o", "t.ir", NULL});
	run(0, (char*[]){argv[4], "--backend=direct", "driver.386.cle", "t.ir", "-o", "driver.bart",
					 NULL});
	add_bytes("gap.com", gap, sizeof gap);
	run(0, (char*[]){argv[1], "gap.com", NULL});
	run(0, (char*[]){argv[2], "gap.com.cle", "-o", "p.ir", NULL});
	run(0, (char*[]){argv[3], "--tier", "loops", "p.ir", "-o", "t.ir", NULL});
	run(0, (char*[]){argv[4], "--backend=direct", "gap.com.cle", "t.ir", "-o", "gap.bart", NULL});
	load();
	int bad = 0;
	for (int i = 0; i < count; i++) {
		bad += check(i);
	}
	bad += check_gap();
	return bad != 0;
}
