#include <assert.h>
#include <stdio.h>

#include "fast/fast.c"

static const u8 image[] = {0xb0, 0x01, 0xeb, 0xfe};
static const u8 patched[] = {0xb0, 0x02, 0xeb, 0xfe};

static unsigned entries;

static u32 translated(AotState* s, u32 label) {
	entries++;
	s->r[0] = (s->r[0] & ~0xffu) | 1;
	s->eip = 0x12;
	s->steps--;
	return AOT_INTERP;
}
static AotFn* const functions[] = {translated};
static const AotRange ranges[] = {{0x10, 0x14}};
static const u16 segments[] = {0};
static const u32 relocations[] = {0x7fffffffu};
static AotEntry hash[4];
static Bart module;

static int disk(void* opaque, int port, uint8_t* buf, int size, int count) {
	assert(port == 0x1f0 && size * count >= (int)sizeof patched);
	memcpy(buf, patched, sizeof patched);
	return sizeof patched / size;
}

static unsigned run(CPUI386* cpu, unsigned ip) {
	cpu->next_ip = ip;
	cpu->gprx[0].r32 = 0;
	assert(aot_exec_module(cpu, 2000));
	return cpu->gprx[0].r32 & 0xff;
}

static void prepare(CPUI386* cpu, const u8* code, size_t size) {
	cpui386_reset(cpu);
	assert(set_seg(cpu, SEG_CS, 0x1000));
	assert(set_seg(cpu, SEG_DS, 0x3000));
	assert(set_seg(cpu, SEG_ES, 0x1000));
	assert(set_seg(cpu, SEG_SS, 0x3000));
	cpu->flags = 2;
	cpu->cc.mask = 0;
	cpu->intr = false;
	memset(cpu->phys_mem, 0, cpu->phys_mem_size);
	memcpy(cpu->phys_mem + 0x10010, image, sizeof image);
	memcpy(cpu->phys_mem + 0x10200, code, size);
	aot_s.cpu = cpu;
	aot_s.mem = cpu->phys_mem;
	aot_s.rs = 0x1000;
	aot_s.code_lo = 0x10010;
	aot_s.code_n = sizeof image;
	aot_module_found = true;
	bart_watch_lo = 0x10010;
	bart_watch_hi = 0x10014;
	ftlb_check(cpu);
	ftlb_flush(cpu);
	memset(aot_recent, 0, sizeof aot_recent);
	memset(aot_seen, 0, sizeof aot_seen);
	aot_code_check_epoch = 1;
	bart_dirty = false;
}

static int runs_stale_code(CPUI386* cpu, const char* name, const u8* code, size_t size) {
	prepare(cpu, code, size);
	unsigned before = entries;
	assert(run(cpu, 0x10) == 1);
	assert(entries > before);
	run(cpu, 0x200);
	assert(!memcmp(cpu->phys_mem + 0x10010, patched, sizeof patched));
	unsigned al = run(cpu, 0x10);
	printf("%s: patched code %s\n", name, al == 2 ? "ran" : "did not run, stale translation");
	return al != 2;
}

static const struct {
	const char* name;
	u32 code, di, n, size;
	int df, hit;
} stores[] = {
	{"longer than the store address", 0x1000, 0x800, 0x4000, 1, 1, 1},
	{"forward past offset FFFF", 0x10, 0xfffe, 0x20, 1, 1, 1},
	{"backward past offset 0", 0xfff0, 2, 0x20, 1, -1, 1},
	{"backward into code", 0x10, 0x20, 0x20, 1, -1, 1},
	{"word at offset FFFF", 0x10000, 0xfffd, 2, 2, 1, 1},
	{"short of code", 0x10, 0, 8, 2, 1, 0},
	{"beyond code", 0x1000, 0x2000, 0x100, 4, 1, 0},
};

static int joined(CPUI386* cpu) {
	static const u8 bytes[] = {0xb0, 0x01, 0, 0, 0xeb, 0xfe, 0, 0, 0x90, 0x90};
	static const u8 loaded[] = {0xb0, 0x01, 0, 0x10, 0xeb,
								0x0e, 0,    0, 0x90, 0xa0};
	static const u32 moved[] = {2, 4, 8, 0x7fffffffu};
	static const AotRange parts[] = {
		{0x10, 0x12, 1}, {0x14, 0x16, 2}, {0x18, 0x1a}};
	const Bart* before = bart;
	Bart split = *before;
	split.hi = 0x10 + sizeof bytes;
	split.range = parts;
	split.image = bytes;
	split.reloc = moved;
	bart = &split;
	int wrong = 0;
	for (unsigned i = 0; i < sizeof bytes; i++) {
		bool code = i % 4 < 2;
		memcpy(cpu->phys_mem + 0x10010, loaded, sizeof loaded);
		cpu->phys_mem[0x10010 + i] ^= 1;
		if (aot_same(cpu->phys_mem, 0x1000, 0) == code) {
			printf("joined function: changed byte %u %s\n", i,
				   code ? "is missed" : "is not its code, but it turns stale");
			wrong++;
		}
	}
	bart = before;
	printf("joined function: %d wrong\n", wrong);
	return wrong;
}

static int intervals(void) {
	int wrong = 0;
	for (unsigned i = 0; i < sizeof stores / sizeof *stores; i++) {
		u32 base = i ? 0x20000 : 0;
		aot_s.code_lo = base + stores[i].code;
		aot_s.code_n = 4;
		aot_s.df = stores[i].df;
		int hit = !!AOT_REP_STORE(&aot_s, base, stores[i].di, stores[i].n, stores[i].size);
		if (hit != stores[i].hit) {
			printf("REP store %s: overlap %d, expected %d\n", stores[i].name, hit, stores[i].hit);
			wrong++;
		}
	}
	aot_s.code_lo = 0x1000;
	aot_s.code_n = 0x8000;
	if (!aot_invalidate_if_range_hits_code(&aot_s, 0x800, 0x4000)) {
		printf("aot_invalidate_if_range_hits_code misses a store that starts below the code\n");
		wrong++;
	}
	printf("REP store overlap: %d wrong\n", wrong);
	return wrong;
}

int main(void) {
	static const u8 store[] = {0x2e, 0xc6, 0x06, 0x11, 0x00, 0x02, 0xeb, 0xfe};
	static const u8 words[] = {0x2e, 0xc7, 0x06, 0x10, 0x00, 0xb0, 0x02, 0xeb, 0xfe};
	static const u8 string[] = {0x0e, 0x07, 0xbf, 0x11, 0x00, 0xb0, 0x02, 0xfc, 0xaa, 0xeb, 0xfe};
	static const u8 insw[] = {0xbf, 0x10, 0x00, 0xba, 0xf0, 0x01, 0xb9, 0x02, 0x00, 0xfc, 0xf3, 0x6d, 0xeb, 0xfe};
	module.lo = 0x10;
	module.hi = 0x14;
	module.functions = 1;
	module.slots = 4;
	module.shift = 30;
	module.hash = hash;
	module.fn = functions;
	module.range = ranges;
	module.segs = segments;
	module.reloc = relocations;
	module.image = image;
	hash[(0x10 * 0x9E3779B1u) >> 30] = (AotEntry){0x10, 0, 0};
	bart = &module;
	CPU_CB* callbacks;
	CPUI386* cpu = cpui386_new(3, calloc(1, 0x110000), 0x110000, &callbacks);
	callbacks->io_read_string = disk;
	int stale = runs_stale_code(cpu, "16-bit store", store, sizeof store);
	stale += runs_stale_code(cpu, "16-bit word store", words, sizeof words);
	stale += runs_stale_code(cpu, "16-bit string store", string, sizeof string);
	stale += runs_stale_code(cpu, "disk read by REP INSW", insw, sizeof insw);
	stale += joined(cpu);
	stale += intervals();
	return stale != 0;
}
