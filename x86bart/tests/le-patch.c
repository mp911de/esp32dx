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

static int load_file(const char* name, u8* file, size_t size, bool loads) {
	u32 crc = bart_crc32(0, file + BARTFILE_CRC_START, size - BARTFILE_CRC_START);
	memcpy(file + offsetof(BartfileHeader, crc), &crc, sizeof crc);
	unlink("damaged");
	add_bytes("damaged", file, size);
	NeFile* const files = ne_files;
	const bool loaded = ne_load("damaged");
	ne_files = files;
	printf("%s: %s, the Bartfile %s\n", name, loaded == loads ? "ok" : "wrong",
		   loaded ? "loads" : "is rejected");
	return loaded != loads;
}

static int damage(const char* name, size_t at, u32 value, bool loads) {
	static u8 file[1 << 16];
	size_t size = read_bytes("driver.bart", file, sizeof file);
	memcpy(file + at, &value, sizeof value);
	return load_file(name, file, size, loads);
}

static int fill_slots(size_t slots, u32 used) {
	static u8 file[1 << 16];
	size_t size = read_bytes("driver.bart", file, sizeof file);
	BartfileSlot* slot = (BartfileSlot*)(file + slots);
	for (u32 i = 0; i < ne_files->head.nslot; i++) {
		if (!slot[i].key) {
			slot[i] = slot[used];
		}
	}
	return load_file("no empty slot", file, size, false);
}

static int load(void) {
	ne_scan();
	if (!ne_on) {
		fail("driver.bart does not load");
	}
	const NeFile* f = ne_files;
	u32 used = 0;
	while (!f->slot[used].key) {
		used++;
	}
	const u32 key = f->slot[used].key;
	const size_t slot = (const u8*)&f->slot[used] - f->data;
	const size_t segment = (const u8*)f->segment - f->data;
	return damage("undamaged", slot, key, true) +
		   damage("slot with segment 0", slot, key & ((1u << NE_SHIFT) - 1) | 4,
				  false) +
		   damage("slot of a function outside its segment",
				  segment + offsetof(BartfileSegment, nfunction), 1, false) +
		   fill_slots((const u8*)f->slot - f->data, used);
}

static void segments(bool on, int ring) {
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

static void paging(bool on) {
	cpu->cr0 = on ? CR0_PG | 1 : 0;
	cpu->flags = 2;
	segments(on, 0);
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
	paging(false);
	cpu->gprx[7].r32 = BASE + PATCHED;
	run_at(REAL);
	paging(true);
	run_at(BASE);
}

static void jump_from_another_page(void) { run_at(STUB); }

static void jump_to_another_page(void) {
	cpu->gprx[2].r32 = 0;
	run_at(STUB);
}

static void interrupt_ring_3(void) {
	run_at(BASE);
	segments(true, 3);
	run_at(USER);
	segments(true, 0);
	run_at(BASE);
	segments(true, 3);
	cpu->next_ip = USER + 2;
	if (!aot_exec(cpu, STEPS) && (cpu->excno != EX_PF || cpu->cr2 != DATA)) {
		fail("exception %d at %x", cpu->excno, cpu->ip);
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
};

static void start(bool translate) {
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
	paging(true);
	memset(cpu->gprx, 0, sizeof cpu->gprx);
	cpu->gprx[2].r32 = 1;
	cpu->gprx[4].r32 = STACK;
	cpu->gprx[6].r32 = DATA;
	ne_epoch++;
	ne_forget();
	ne_stepping = !translate;
}

static int check(int i) {
	start(false);
	checks[i].run();
	const u32 want = cpu->gprx[3].r32;
	memcpy(interpreted, memory, sizeof memory);
	start(true);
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
	int bad = load();
	for (int i = 0; i < sizeof checks / sizeof *checks; i++) {
		bad += check(i);
	}
	return bad != 0;
}
