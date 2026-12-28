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
	FAR = 0x60,
	CALLED = 0x70,
	TARGET = 0x74,
	STEPS = 100,
};

static const u8 driver[TARGET + 4] = {
	0x85, 0xd2, 0x0f, 0x84, FAR - 8, 0,
	0,    0,    0xb9, 2,    0,       0,
	0,    0xbb, 0x22, 0x22, 0x22,    0x22,
	0xc7, 0x06, 0x33, 0x33, 0x33,    0x33,
	0x49, 0x75, 0xf2, 0xeb, 0xfe,    [FAR] = 0xbb,
	0x44, 0x44, 0x44, 0x44, 0xe8,    CALLED - FAR - 10,
	0,    0,    0,    0xeb, 0xfe,    [CALLED] = 0xc3,
};
static const u8 stub[] = {0xe9, (u8)(BASE - STUB - 5), (BASE - STUB - 5) >> 8,
						  0, 0};
static const u8 user[] = {0xeb,      0xfe, 0x8b, 0x1d, 0,
						  DATA >> 8, 0,    0,    0xeb, 0xfe};
static const u8 real[] = {0xc7, 0x05, 0x55, 0x55, 0xeb, 0xfe};

static u8 memory[RAM], interpreted[RAM];
static CPUI386* cpu;

enum paging { PAGING_OFF, PAGING_ON };
enum ring { RING_0 = 0, RING_3 = 3 };
enum engine { INTERPRETED, TRANSLATED };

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

static void check_loading(void) {
	ne_scan();
	if (ne_mode != NE_ON) {
		fail("driver.bart does not load");
	}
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

static void run_ring_3(void) {
	for (u32 page = STACK >> 12; page <= (BASE + sizeof driver) >> 12; page++) {
		AOT_M32(memory + TABLE + page * 4) |= 4;
	}
	tlb_clear(cpu);
	set_segments(PAGING_ON, RING_3);
	run_at(BASE);
}

static void supervisor_page_from_ring_3(void) {
	run_at(BASE);
	set_segments(PAGING_ON, RING_3);
	cpu->gprx[3].r32 = 0;
	cpu->next_ip = BASE;
	if (aot_exec(cpu, STEPS) || cpu->excno != EX_PF || cpu->cr2 != BASE) {
		fail("ring 3 runs a supervisor page without a page fault");
	}
}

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
};

static void reset_guest(enum engine engine) {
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
	cpu->cr3 = DIRECTORY;
	set_paging(PAGING_ON);
	memset(cpu->gprx, 0, sizeof cpu->gprx);
	cpu->gprx[2].r32 = 1;
	cpu->gprx[4].r32 = STACK;
	cpu->gprx[6].r32 = DATA;
	ne_epoch++;
	ne_forget();
	ne_mode = engine == TRANSLATED ? NE_ON : NE_PAUSED;
}

static int check(int i) {
	reset_guest(INTERPRETED);
	checks[i].run();
	const u32 want = cpu->gprx[3].r32;
	memcpy(interpreted, memory, sizeof memory);
	reset_guest(TRANSLATED);
	const uint64_t before = insns_native;
	checks[i].run();
	const u32 ebx = cpu->gprx[3].r32;
	const u32 translated = insns_native - before;
	u32 at = 0;
	while (at < RAM && memory[at] == interpreted[at]) {
		at++;
	}
	const bool good =
		want == checks[i].ebx && ebx == want && at == RAM && translated;
	printf("%s: %s, EBX %08x, interpreted %08x, %u translated", checks[i].name,
		   good ? "ok" : "wrong", ebx, want, translated);
	if (at < RAM) {
		printf(", RAM differs at %x: %02x, interpreted %02x", at, memory[at],
			   interpreted[at]);
	}
	putchar('\n');
	return !good;
}

int main(int argc, char** argv) {
	if (argc != 5) {
		fail("Usage: le-patch CLETS QGEN LISA FRINC");
	}
	enter_work();
	write_driver();
	run(0, (char*[]){argv[1], "--format", "le", "driver.386", NULL});
	run(0, (char*[]){argv[2], "driver.386.cle", "-o", "p.ir", NULL});
	run(0, (char*[]){argv[3], "--tier", "none", "p.ir", "-o", "t.ir", NULL});
	run(0, (char*[]){argv[4], "driver.386.cle", "t.ir", "-o", "driver.bart",
					 NULL});
	cpu = cpui386_new(3, (char*)memory, RAM, NULL);
	check_loading();
	int bad = 0;
	for (int i = 0; i < sizeof checks / sizeof *checks; i++) {
		bad += check(i);
	}
	return bad != 0;
}
