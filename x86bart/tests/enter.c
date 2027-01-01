#include <stdio.h>

#define bartfile_dos_ranges probe_ranges
#define bartfile_dos_range probe_range
#include "fast/fast.c"
#undef fast_exec

enum { RAM = 0x200000, DIRECTORY = 0x2000, TABLE = 0x4000, MAPPED = 0x67 };
enum { CS = 0xffff, BASE = CS << 4 };
enum {
	LONG = 0x100100,
	LONG_END = LONG + 0x20,
	SHORT = 0x100200,
	FAR = 0x102000
};

static u8 memory[RAM];
static CPUI386* cpu;
static int calls;

static void aot_import(CPUI386* cpu, s32 steps) {
	aot_take(cpu, steps);
	aot_s.store_from = aot_store_from(&aot_s, aot_code_lo, aot_code_n);
}

BartfileRanges probe_ranges(const BartfileProgram* p, uint32_t function) {
	return (BartfileRanges){.rest = LONG & 0xffff, .end = LONG_END & 0xffff};
}

bool probe_range(BartfileRanges* r, uint32_t* from, uint32_t* bytes) {
	*from = r->rest;
	*bytes = r->end - r->rest;
	r->rest = r->end;
	return *bytes;
}

enum { POPF = 0x9d, INT = 0xcd, IRET = 0xcf, STI = 0xfb };
static u8 native_opcode;

static u32 run_native(AotState* s, u32 label) {
	LOAD();
	calls++;
	switch (native_opcode) {
		case 0x8b: {
			FIP(eip, 0);
			u32 value = LD16(ds_base + lo16(edi));
			SET16(eax, value);
			JUMP_OUT(eip + 2);
		}
		case 0xf7: {
			FIP(eip, 0);
			u32 at = ds_base + lo16(edi), value = LD_FOR_UPDATE16(at);
			ST16(at, ~value);
			JUMP_OUT(eip + 2);
		}
		case 0x89:
			FIP(eip, 0);
			ST16(ds_base + lo16(edi), eax);
			JUMP_OUT(eip + 2);
		case POPF:
			NATIVE_POPF(eip + 1);
			JUMP_OUT(eip + 1);
		case INT:
			NATIVE_INT(memory[cs_base + eip + 1], eip, eip + 2);
		case IRET:
			NATIVE_IRET(eip);
		case 0xec:
			FIP(eip, 0);
			COUNT(1);
			PORT_READ(1, edx, eip + 1);
			JUMP_OUT(eip + 1);
		case 0xef:
			FIP(eip, 0);
			COUNT(1);
			PORT_WRITE(2, edx, eip + 1);
			JUMP_OUT(eip + 1);
		default:
			NATIVE_STI(eip);
			JUMP_OUT(eip + 1);
	}
	WRITE_BACK_AND_RETURN();
}

static int differs(const char* what, int got, int wanted) {
	if (got == wanted) {
		return 0;
	}
	printf("%s: %d, expected %d\n", what, got, wanted);
	return 1;
}

static bool translated(void) {
	aot_import(cpu, 1);
	const u32 got = run_native(&aot_s, 0);
	aot_export(cpu);
	cpu->cycle += 1 - aot_s.steps;
	cpu->ifetch.paddr = 0;
	return got != AOT_INTERP || fast_exec(cpu, 1);
}

static int flags_differ(u8 code, u32 flags, u16 popped) {
	enum { STACK = 0x10100, HANDLER = 0x300, VECTOR = 0x40 };
	native_opcode = memory[SHORT] = code;
	memory[SHORT + 1] = code == INT ? VECTOR : 0x90;
	memory[SHORT + 2] = 0x90;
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
	seg_changes++;
	calls = 0;
	translated();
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
	seg_changes++;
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
	native_opcode = memory[SHORT] = code;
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
		seg_changes++;
		calls = 0;
		bool ran = k ? translated() : fast_exec(cpu, 1);
		same += !ran && calls == k;
		ip[k] = cpu->ip, cr2[k] = cpu->cr2, no[k] = cpu->excno, sp[k] = REGi(4);
	}
	*cpu = before;
	seg_changes++;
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

static int without_memory(u8 code, u8 form, u32 offset, u32 entry) {
	enum { DS_VALUE = 0xd000, PAGE = DS_VALUE >> 8, BEFORE = 0x1234, KEPT = 0x5a5a };
	const u32 at = DS_VALUE * 16 + offset;
	native_opcode = memory[SHORT] = code;
	memory[SHORT + 1] = form;
	map(PAGE + 1, entry);
	set_seg(cpu, SEG_DS, DS_VALUE);
	REGi(0) = 0xbeef;
	REGi(7) = offset;
	AOT_M16(memory + at) = KEPT;
	cpu->next_ip = SHORT - BASE;
	static CPUI386 before;
	before = *cpu;
	uword ip[2], cr2[2], err[2];
	int no[2], same = 0;
	for (int k = 0; k < 2; k++) {
		*cpu = before;
		seg_changes++;
		calls = 0;
		bool ran = k ? translated() : fast_exec(cpu, 1);
		same += !ran && calls == k && REGi(0) == 0xbeef && AOT_M16(memory + at) == KEPT;
		ip[k] = cpu->ip, cr2[k] = cpu->cr2, no[k] = cpu->excno, err[k] = cpu->excerr;
	}
	bool restored = true;
	for (int paged = 0; paged < 2; paged++) {
		*cpu = before;
		seg_changes++;
		aot_import(cpu, 1);
		cpu->cr2 = BEFORE, cpu->excerr = BEFORE, cpu->excno = BEFORE;
		aot_paged = paged;
		u32 status = code == 0x8b ? aot_read16(&aot_s, at) >> 32
					 : code == 0xf7 ? aot_modify16(&aot_s, at) >> 32
									: aot_write16(&aot_s, at, 0);
		aot_paged = false;
		restored &= status == AOT_INTERP && cpu->cr2 == BEFORE &&
					cpu->excerr == BEFORE && cpu->excno == BEFORE;
	}
	*cpu = before;
	seg_changes++;
	set_seg(cpu, SEG_DS, 0x1000);
	map(PAGE + 1, (PAGE + 1) << 12 | MAPPED);
	if (same == 2 && restored && no[0] == EX_PF && no[1] == EX_PF && ip[0] == ip[1] &&
		cr2[0] == cr2[1] && err[0] == err[1]) {
		return 0;
	}
	printf(
		"%02x at %x with page entry %x: IP %x, address %x, exception %d, error %x, "
		"expected %x, %x, %d, %x, %d of 2 runs fault alone, exception state %s\n",
		code, at, entry, ip[1], cr2[1], no[1], err[1], ip[0], cr2[0], no[0], err[0],
		same, restored ? "restored" : "changed");
	return 1;
}

static int without_page(void) {
	int bad = 0;
	for (u32 offset = 0xfff; offset < 0x1002; offset += 2) {
		bad += without_memory(0x8b, 0x05, offset, 0);
		bad += without_memory(0xf7, 0x15, offset, 0);
		bad += without_memory(0x89, 0x05, offset, 0);
		bad += without_memory(0xf7, 0x15, offset, 0xd1000 | (MAPPED & ~2));
		bad += without_memory(0x89, 0x05, offset, 0xd1000 | (MAPPED & ~2));
	}
	return bad;
}

static void setup(void) {
	cpui386_reset(cpu);
	for (int k = 0; k < 6; k++) {
		set_seg(cpu, k, k == SEG_CS ? CS : 0x1000);
	}
	cpu->flags = 2;
	cpu->cc.mask = 0;
}

static int port_calls, port_at, port_value;
extern int probe_vga_calls, probe_vga_at, probe_vga_value;
static bool port_interrupts;

static u8 port_in(void* context, int port) {
	port_calls++, port_at = port;
	return 0x5a;
}

static void port_out(void* context, int port, u16 value) {
	port_calls++, port_at = port, port_value = value;
	cpu->intr |= port_interrupts;
}

static int ports(const char* mode, u32 wanted) {
	int bad = 0;
	cpu->cb.io_read8 = port_in;
	cpu->cb.io_write16 = port_out;
	for (int k = 0; k < 3; k++) {
		const u8 code = k ? 0xef : 0xec;
		const u32 flags = cpu->flags;
		native_opcode = memory[SHORT] = code;
		port_interrupts = k == 2;
		port_calls = probe_vga_calls = port_value = 0;
		cpu->flags |= IF;
		cpu->next_ip = SHORT - BASE;
		REGi(0) = 0x12345678;
		REGi(2) = 0x103c8;
		seg_changes++;
		aot_import(cpu, 5);
		const u32 got = run_native(&aot_s, 0);
		const u32 status = k == 2 && wanted != AOT_INTERP ? AOT_LEAVE : wanted;
		const bool refused = status == AOT_INTERP;
		const bool same = got == (refused ? AOT_INTERP : AOT_LEAVE) && port_calls + probe_vga_calls == !refused &&
						  (refused || (probe_vga_calls ? probe_vga_at : port_at) == 0x3c8) && (!k || refused || (probe_vga_calls ? probe_vga_value : port_value) == 0x5678) &&
						  aot_s.r[0] == (k || refused ? 0x12345678u : 0x1234565au) &&
						  aot_s.eip == SHORT - BASE + !refused && aot_waiting(&aot_s) == (k == 2 && !refused);
		bad += differs(mode, same, 1);
		cpu->intr = false;
		cpu->flags = flags;
	}
	return bad;
}

static bool vga_write(u32 value, u32 size, bool allowed) {
	probe_vga_calls = port_calls = port_value = 0;
	if (aot_port_write(&aot_s, 0x3c8, value, size) != (allowed ? AOT_CONTINUE : AOT_INTERP)) return false;
	if (!allowed) return !(probe_vga_calls + port_calls);
	return probe_vga_calls ? probe_vga_at == 0x3c8 && probe_vga_value == value : port_at == 0x3c8 && port_value == value;
}

static bool vga_access(bool allowed) {
	const bool wrote = vga_write(0x5678, 2, allowed) && vga_write(0x9a, 1, allowed);
	probe_vga_calls = port_calls = 0;
	const u64 read = aot_port_read(&aot_s, 0x3c8, 1);
	return wrote && read == AOT_RESULT(allowed ? 0x5a : 0, allowed ? AOT_CONTINUE : AOT_INTERP) && probe_vga_calls + port_calls == allowed;
}

static bool vga_accesses(bool allowed) {
	bool same = true;
	for (int i = 0; i < 20; i++) same &= vga_access(allowed);
	return same;
}

static int vga_ports(u32 task, u8* allowed) {
	int bad = 0;
	u32 before[0x110];
	memcpy(before, memory + TABLE, sizeof before);
	port_interrupts = false;
	for (u32 page = 0; page < 0x110; page++) {
		map(page, page << 12 | (page == task >> 12 || page == TABLE >> 12 || page == DIRECTORY >> 12 ? MAPPED & ~2 : MAPPED));
	}
	*allowed = 0xfc;
	seg_changes++;
	aot_import(cpu, 5);
	bad += differs("open VGA ports go straight to the VGA", vga_accesses(true) && probe_vga_calls == 1, 1);
	*allowed = 0xff;
	seg_changes++;
	aot_import(cpu, 5);
	bad += differs("a run looks at the port map again", vga_accesses(false), 1);
	*allowed = 0xfc;
	static const u32 written[] = {DIRECTORY, TABLE};
	for (int i = -1; i < 2; i++) {
		map(0x50, (i < 0 ? task : written[i]) | MAPPED);
		seg_changes++;
	aot_import(cpu, 5);
		bool same = vga_accesses(true);
		*allowed = 0xff;
		same &= vga_access(false);
		*allowed = 0xfc;
		bad += differs("a port map the program can write is read each time", same && vga_access(true), 1);
	}
	memcpy(memory + TABLE, before, sizeof before);
	map(task >> 12, task | MAPPED);
	return bad;
}

static int allowed_ports(void) {
	enum { TSS = 0x8000, MAP = 0x68, PORT = 0x3c8 };
	int bad = 0;
	cpu->seg[SEG_TR].flags = SEG_VALID | 0x8b;
	cpu->seg[SEG_TR].base = TSS;
	cpu->seg[SEG_TR].limit = 0x2068;
	AOT_M16(memory + TSS + 102) = MAP;
	memset(memory + TSS + MAP, 0xff, 0x2001);
	u8* allowed = memory + TSS + MAP + PORT / 8;
	const uword cr2 = cpu->cr2 = 0x1234;
	bad += ports("a denied port in V86", AOT_INTERP);
	*allowed = 0xfe;
	aot_import(cpu, 5);
	port_calls = 0;
	bad += differs("a word port with its second byte denied",
				   aot_port_write(&aot_s, PORT, 1, 2) == AOT_INTERP && !port_calls, 1);
	*allowed = 0xfc;
	bad += ports("an allowed port in V86", AOT_CONTINUE);
	u32 seed = 1;
	int unlike = 0;
	for (int i = 0; i < 100000; i++) {
		seed = seed * 1103515245 + 12345;
		const u32 port = seed >> 16 & 0xffff, size = 1 << (seed >> 14 & 1);
		AOT_M16(memory + TSS + MAP + port / 8) = seed >> 8 & seed >> 3;
		cpu->seg[SEG_TR].limit = seed & 0x700 ? 0x2068 : 60 + (seed >> 4 & 0xfff);
		const bool open = aot_port_open(cpu, port, size);
		if (open != check_ioperm(cpu, port, size * 8) && ((TSS + MAP + port / 8) & 0xfff) != 0xfff) unlike++;
		if (open && !check_ioperm(cpu, port, size * 8)) unlike++;
	}
	bad += differs("random port maps", unlike, 0);
	cpu->seg[SEG_TR].limit = 0x2068;
	cpu->cr2 = cr2;
	memset(memory + TSS + MAP, 0xff, 0x2001);
	*allowed = 0xfc;
	bad += vga_ports(TSS, allowed);
	map(TSS >> 12, 0);
	bad += ports("a port map without a page", AOT_INTERP);
	map(TSS >> 12, TSS | MAPPED);
	bad += differs("the fault address after a denied port", cpu->cr2 == cr2, 1);
	cpu->seg[SEG_TR].limit = 0;
	return bad;
}

static u8 video[0x20000];
static int video_blocks, video_elements;
static bool video_refuses;

static u8 video_in8(void* context, uword at) {
	return video[at - 0xa0000];
}

static void video_out8(void* context, uword at, u8 value) {
	video_elements++, video[at - 0xa0000] = value;
}

static void video_out16(void* context, uword at, u16 value) {
	video_elements++, AOT_M16(video + at - 0xa0000) = value;
}

static void video_out32(void* context, uword at, u32 value) {
	video_elements++, AOT_M32(video + at - 0xa0000) = value;
}

static bool video_fill(void* context, uword at, u8 value, uword size) {
	if (video_refuses) {
		return false;
	}
	video_blocks++;
	memset(video + at - 0xa0000, value, size);
	return true;
}

static int fills(void) {
	static const struct {
		u32 size, value, di, count;
		int step;
		bool refuses, block;
	} runs[] = {
		{1, 0x5a, 0x1003, 77, 1, false, true},		  {2, 0x5a5a, 0x1002, 38, 1, false, true},
		{4, 0x5a5a5a5a, 0x1004, 19, 1, false, true},  {2, 0x5a5b, 0x1002, 38, 1, false, false},
		{4, 0x5a5b5a5b, 0x1004, 19, 1, false, false}, {1, 0x5a, 0x1003, 77, -1, false, false},
		{1, 0x5a, 0xfff0, 77, 1, false, false},		  {1, 0x5a, 0x1003, 77, 1, true, false},
	};
	int bad = 0;
	cpu->cb.iomem_read8 = video_in8;
	cpu->cb.iomem_write8 = video_out8;
	cpu->cb.iomem_write16 = video_out16;
	cpu->cb.iomem_write32 = video_out32;
	cpu->cb.iomem_fill = video_fill;
	for (u32 k = 0; k < sizeof runs / sizeof *runs; k++) {
		static u8 wanted[sizeof video];
		memset(video, 0, sizeof video);
		memset(wanted, 0, sizeof wanted);
		for (u32 i = 0; i < runs[k].count; i++) {
			memcpy(wanted + ((runs[k].di + i * runs[k].step * runs[k].size) & 0xffff), &runs[k].value, runs[k].size);
		}
		aot_import(cpu, 1 << 20);
		aot_s.base[0] = 0xa0000;
		aot_s.df = runs[k].step;
		aot_s.r[0] = runs[k].value;
		aot_s.r[1] = runs[k].count;
		aot_s.r[7] = runs[k].di;
		video_refuses = runs[k].refuses;
		video_blocks = video_elements = 0;
		const u32 got = aot_repeat(&aot_s, runs[k].size << 8 | 0xaa);
		const bool same = got == AOT_CONTINUE && !memcmp(video, wanted, sizeof video) && !aot_s.r[1] &&
						  aot_s.r[7] == ((runs[k].di + runs[k].count * runs[k].step * runs[k].size) & 0xffff);
		bad += differs("a fill of video memory", same, 1) +
			   differs("blocks of a fill", video_blocks, runs[k].block) +
			   differs("elements of a fill", video_elements, runs[k].block ? 0 : runs[k].count);
	}
	extern uint8_t* probe_text;
	probe_text = video;
	for (u32 size = 2; size <= 4; size += 2) {
		memset(video, 0, sizeof video);
		aot_import(cpu, 1 << 20);
		aot_s.base[0] = 0xb8000;
		aot_s.r[0] = 0x07410720;
		aot_s.r[1] = 25;
		aot_s.r[7] = 0xa2;
		video_elements = 0;
		bool same = aot_repeat(&aot_s, size << 8 | 0xaa) == AOT_CONTINUE && !video_elements;
		for (u32 at = 0; at < 0x200; at += 2) {
			const u32 i = (at - 0xa2) / 2;
			same &= AOT_M16(video + at * 4) == (i >= 25 * size / 2 ? 0 : size == 4 && i % 2 ? 0x0741 : 0x0720);
		}
		bad += differs("a fill of text memory", same, 1);
	}
	probe_text = NULL;
	aot_import(cpu, 5);
	return bad;
}

static bool stores(u32 at, u16 value) {
	memory[SHORT] = 0x89, memory[SHORT + 1] = 0x05;
	set_seg(cpu, SEG_DS, 0xa000);
	REGi(0) = value;
	REGi(7) = at;
	cpu->next_ip = SHORT - BASE;
	return fast_exec(cpu, 1);
}

static int video_pages(void) {
	enum { PAGE = 0xa1, AT = 0x1234, OTHER_DIRECTORY = 0x5000, OTHER_TABLE = 0x6000 };
	int bad = 0;
	cpu->flags = VM | 0x3002;
	memset(video, 0, sizeof video);
	bad += differs("a store to video memory", stores(AT, 0x1111) && AOT_M16(video + AT) == 0x1111, 1);
	AOT_M32(memory + TABLE + PAGE * 4) = 0;
	for (int k = 0; k < tlb_size; k++) {
		cpu->tlb.tab[k].lpgno = -1;
	}
	bad += differs("the next store without a page walk", stores(AT, 0x2222) && AOT_M16(video + AT) == 0x2222, 1);
	tlb_clear(cpu);
	bad += differs("a store after the page is gone",
				   !stores(AT, 0x3333) && cpu->excno == EX_PF && AOT_M16(video + AT) != 0x3333, 1);
	map(PAGE, 0xb8000 | MAPPED);
	bad += differs("a store after the page moved", stores(AT, 0x4444) && AOT_M16(video + 0x18234) == 0x4444, 1);
	map(PAGE, 0x50000 | MAPPED);
	bad += differs("a store after the page became RAM", stores(AT, 0x5555) && AOT_M16(memory + 0x50234) == 0x5555, 1);
	map(PAGE, PAGE << 12 | (MAPPED & ~2));
	ftlb_check(cpu);
	bad += differs("a read of a read-only page", fast_mmio_addr(cpu, 0xa1234, 2, 0), 0xa1234) +
		   differs("a store after that read", !stores(AT, 0x6666) && AOT_M16(video + AT) != 0x6666, 1);
	map(PAGE, PAGE << 12 | (MAPPED & ~4));
	cpu->cpl = 0;
	ftlb_check(cpu);
	bad += differs("a supervisor page at CPL 0", fast_mmio_addr(cpu, 0xa1234, 2, 1), 0xa1234);
	cpu->cpl = 3;
	ftlb_check(cpu);
	bad += differs("a supervisor page at CPL 3", fast_mmio_addr(cpu, 0xa1234, 2, 1), -1);
	map(PAGE, PAGE << 12 | MAPPED);
	bad += differs("a store before CR3 changes", stores(AT, 0x7777), 1);
	memcpy(memory + OTHER_DIRECTORY, memory + DIRECTORY, 4096);
	memcpy(memory + OTHER_TABLE, memory + TABLE, 4096);
	AOT_M32(memory + OTHER_DIRECTORY) = OTHER_TABLE | 0x27;
	AOT_M32(memory + OTHER_TABLE + PAGE * 4) = 0xb8000 | MAPPED;
	cpu->cr3 = OTHER_DIRECTORY;
	for (int k = 0; k < tlb_size; k++) {
		cpu->tlb.tab[k].lpgno = -1;
	}
	bad += differs("a store after CR3 changed", stores(AT, 0x8888) && AOT_M16(video + 0x18234) == 0x8888, 1);
	cpu->cr3 = DIRECTORY;
	tlb_clear(cpu);
	bad += differs("a store across two pages", stores(0x1fff, 0x9999) && AOT_M16(video + 0x1fff) == 0x9999, 1);
	set_seg(cpu, SEG_DS, 0x1000);
	return bad;
}

static int left_in_tlb(void) {
	int left = 0;
	for (int i = 0; i < 2 * FTLB_N; i++) left += ftlb_both[0][i].rtag != (uword)-1 || ftlb_both[0][i].wtag != (uword)-1;
	return left;
}

static int filled_in_tlb(int pages, int cpl) {
	int filled = 0;
	cpu->cpl = cpl;
	ftlb_check(cpu);
	for (int page = 0; page < pages; page++) {
		const u32 frame = AOT_M32(memory + (cpu->cr3 & ~4095u)) & ~4095u, entry = AOT_M32(memory + frame + page * 4);
		filled += ftlb_miss(cpu, page << 12, 4, page & 1) == memory + (entry & ~4095u);
	}
	return filled;
}

static int flushed(void) {
	enum { OTHER_DIRECTORY = 0x5000, OTHER_TABLE = 0x6000, KEPT = 0x7000, FREE = 0x100, FRAMES = RAM / 4096 - FREE };
	static const int counts[] = {1, 127, 128, 129, 300, FTLB_N};
	int bad = 0;
	memcpy(memory + KEPT, memory + TABLE, 4096);
	AOT_M32(memory + OTHER_DIRECTORY) = OTHER_TABLE | 0x27;
	for (int page = 0; page < FTLB_N; page++) {
		AOT_M32(memory + TABLE + page * 4) = (FREE + page % FRAMES) << 12 | MAPPED;
		AOT_M32(memory + OTHER_TABLE + page * 4) = (FREE + (page + 1) % FRAMES) << 12 | MAPPED;
	}
	tlb_clear(cpu);
	ftlb_check(cpu);
	bad += differs("entries after a flush", left_in_tlb(), 0);
	for (u32 i = 0; i < sizeof counts / sizeof *counts; i++) {
		const int n = counts[i];
		bad += differs("entries filled at CPL 3", filled_in_tlb(n, 3), n) + differs("entries filled at CPL 0", filled_in_tlb(n, 0), n);
		bad += differs("entries in use", left_in_tlb(), 2 * n);
		cpu->cr3 = i & 1 ? DIRECTORY : OTHER_DIRECTORY;
		for (int k = 0; k < tlb_size; k++) cpu->tlb.tab[k].lpgno = -1;
		ftlb_check(cpu);
		bad += differs("entries after CR3 changed", left_in_tlb(), 0);
		bad += differs("entry filled after the flush", filled_in_tlb(1, 3), 1) + differs("one entry in use", left_in_tlb(), 1);
		tlb_clear(cpu);
		ftlb_check(cpu);
		bad += differs("entries after the next flush", left_in_tlb(), 0);
	}
	cpu->cr3 = DIRECTORY;
	cpu->cpl = 3;
	memcpy(memory + TABLE, memory + KEPT, 4096);
	tlb_clear(cpu);
	ftlb_check(cpu);
	return bad;
}

static int logged(const char* what, u32 pages) {
	const int bad = differs(what, (int)(bart_code_writes - pages), 0);
	for (u32 page = 0x50; page < 0x54; page++) {
		bart_code_page_seen(page);
	}
	bart_code_writes = 0;
	return bad;
}

static int watched(void) {
	AotState* s = &aot_s;
	aot_import(cpu, 5);
	bart_code_writes = 0;
	bart_code_watch = true;
	for (u32 page = 0x50; page < 0x54; page++) {
		bart_code_page[page] = BART_PAGE_CLEAN;
	}
	aot_import(cpu, 5);
	int bad = differs("a store beside watched code", aot_store_from(s, 0x10000, 0x1000) == s->ram_end, 1);
	aot_movs(s, 0x30000, 0, 0x50000, 0x800, 0x3000, 1);
	bad += logged("MOVSB over four watched pages", 4);
	aot_stos(s, 0x50000, 0x10, 8, 2, 0x1234);
	bad += logged("STOSW into watched code", 1);
	aot_put(s, 0x51ffe, 4, 0);
	bad += logged("a store over two watched pages", 2);
	aot_stos(s, 0x60000, 0, 8, 1, 0);
	bad += logged("STOSB beside watched code", 0);
	memset(bart_code_page, 0, sizeof bart_code_page);
	bart_code_watch = false;
	return bad;
}

static int half_interrupt(void) {
	enum { VECTOR = 0x40, WORDS = 3 };
	static u8 accepted[1] = {1};
	static ProgramProof proof[2 * PROGRAM_PROOF_WAYS] = {{0, 1 + ((LONG & 0xffff) >> 4), (LONG_END - 1 & 0xffff) >> 4, 0}};
	int half = 0, whole = 0;
	AOT_M32(memory + VECTOR * 4) = 0x12340300;
	static ProgramPlace place = {.origin = LONG & ~0xffff, .size = 0x1000, .functions = 1, .placed = true};
	static u32 frame[2] = {LONG >> 12};
	static __typeof__(*program->owner_of) owner[2] = {{0, 1}};
	program = program_slot;
	*program = (ProgramSlot){.origin = LONG & ~0xffff, .lo = LONG, .accepted = accepted, .proof = proof, .place = &place, .frame = frame, .owner_of = owner, .pages = {1}};
	program->file.head.nfunction = program->file.head.nsegment = 1;
	program_places++;
	bart_code_page[LONG >> 12] = BART_PAGE_CLEAN;
	bart_code_watch = true;
	ftlb_flush(cpu);
	aot_code_lo = LONG;
	aot_code_n = LONG_END - LONG;
	for (int above = 0; above <= WORDS; above++) {
		u8 before[2 * WORDS + 2];
		cpu->next_ip = SHORT - BASE;
		aot_import(cpu, 5);
		aot_s.base[2] = LONG & ~0xffff;
		aot_s.r[4] = (LONG_END & 0xffff) + 2 * above;
		u8* const at = memory + LONG_END + 2 * above - 2 * WORDS;
		memcpy(before, at, 2 * WORDS);
		const u32 sp = aot_s.r[4], result = aot_interrupt(&aot_s, VECTOR);
		if (result == AOT_INTERP) half += memcmp(before, at, 2 * WORDS) || aot_s.r[4] != sp;
		else whole++;
		memcpy(at, before, 2 * WORDS);
	}
	aot_code_lo = aot_code_n = 0;
	bart_code_page[LONG >> 12] = BART_PAGE_UNWATCHED;
	bart_code_watch = false;
	program_places++;
	memset(program_slot, 0, sizeof *program_slot);
	program = NULL;
	return differs("INT whose stack reaches translated code changes something", half, 0) + differs("INT whose stack ends before it", whole, 1);
}

typedef struct {
	u32 cx, si, di, ax, ip, flags;
	long cycle;
	bool repeating;
} StringState;

static u32 string_seed, string_word;

static u32 string_random(void) {
	return (string_seed = string_seed * 1103515245 + 12345) >> 8 & 0xffff;
}

static u8 string_in8(void* context, int port) { return string_word += 0x35; }
static u16 string_in16(void* context, int port) { return string_word += 0x1235; }
static u32 string_in32(void* context, int port) { return string_word += 0x12345677; }
static void string_out8(void* context, int port, u8 v) { string_word = string_word * 31 + v; }
static void string_out16(void* context, int port, u16 v) { string_word = string_word * 31 + v; }
static void string_out32(void* context, int port, u32 v) { string_word = string_word * 31 + v; }

static int string_handovers;

static void string_slice(bool translated, u32 op, u32 length, int budget, StringState* to) {
	if (translated) {
		aot_import(cpu, budget);
		aot_s.eip = 0;
		const u32 got = aot_repeat(&aot_s, op);
		if (got == AOT_CONTINUE || (got == AOT_LEAVE && !cpu->repeating)) aot_s.eip = length;
		aot_export(cpu);
		cpu->cycle = aot_deadline - aot_s.steps;
		budget = got == AOT_INTERP && aot_s.steps > 0 ? aot_s.steps : 0;
		string_handovers += budget > 0;
	}
	if (budget) {
		cpu->ifetch.paddr = 0;
		aot_interpret(cpu, budget);
		if (cpu->next_ip > length) {
			cpu->next_ip = length;
			cpu->cycle--;
		}
	}
	cpu->stop = CPU_RUNNING;
	refresh_flags(cpu);
	cpu->cc.mask = 0;
	*to = (StringState){REGi(1), REGi(6), REGi(7), REGi(0), cpu->next_ip, cpu->flags & 0xcd5, cpu->cycle, cpu->repeating};
}

static int string_clocks(void) {
	enum { AT = 0x5000, FROM = 0x10000, TO = 0x30000, BYTES = 0x4000, SLICES = 400 };
	static const struct { const char* name; u8 code, prefix; } strings[] = {
		{"REP MOVS", 0xa4, 0xf3}, {"REP STOS", 0xaa, 0xf3}, {"REP LODS", 0xac, 0xf3}, {"REPE CMPS", 0xa6, 0xf3}, {"REPNE CMPS", 0xa6, 0xf2},
		{"REPE SCAS", 0xae, 0xf3}, {"REPNE SCAS", 0xae, 0xf2}, {"REP INS", 0x6c, 0xf3}, {"REP OUTS", 0x6e, 0xf3}};
	static u8 source[BYTES], target[BYTES], wanted[BYTES];
	static StringState want[SLICES];
	const CPU_CB callbacks = cpu->cb;
	int bad = 0;
	cpu->cb.io_read8 = string_in8, cpu->cb.io_read16 = string_in16, cpu->cb.io_read32 = string_in32;
	cpu->cb.io_write8 = string_out8, cpu->cb.io_write16 = string_out16, cpu->cb.io_write32 = string_out32;
	cpu->cb.io_read_string = NULL, cpu->cb.io_write_string = NULL;
	cpu->cb.iomem_text = NULL, cpu->cb.iomem_write_string = NULL;
	set_seg(cpu, SEG_CS, AT >> 4);
	set_seg(cpu, SEG_DS, FROM >> 4);
	string_seed = 1;
	for (u32 k = 0; k < sizeof strings / sizeof *strings; k++) {
		int clocks = 0, others = 0;
		string_handovers = 0;
		for (int round = 0; round < 3000; round++) {
			const u32 size = 1u << string_random() % 3, equal = strings[k].prefix == 0xf3, code = strings[k].code, wide = string_random() & 1, checked = wide | (string_random() & 1);
			const bool compare = code == 0xa6 || code == 0xae;
			const u32 count = string_random() % (string_random() & 1 ? 8 : 700), si = 0x1000 + string_random() % 0x800, di = 0x1000 + string_random() % 0x800;
			const bool screen = (code == 0xa4 || code == 0xaa) && string_random() % 4 == 0;
			u8* const to = screen ? video : memory + TO;
			set_seg(cpu, SEG_ES, screen ? 0xa000 : TO >> 4);
			const u32 a = string_random() * 0x10001, sliced = string_random() % 3, seed = string_random();
			u8 bytes[8], *p = bytes;
			if (wide) *p++ = 0x67;
			if (size == 4) *p++ = 0x66;
			*p++ = strings[k].prefix;
			*p++ = code | (size > 1);
			const u32 length = p - bytes;
			*p++ = 0xf4;
			memcpy(memory + AT, bytes, sizeof bytes);
			for (u32 i = 0; i < BYTES; i++) source[i] = string_random();
			if (compare) {
				for (u32 i = 0; i < BYTES; i++) target[i] = code == 0xae ? equal ? a >> 8 * ((i - di) & (size - 1)) : 0 : equal ? source[(i - di + si) & (BYTES - 1)] : ~source[(i - di + si) & (BYTES - 1)];
				const u32 stop = (string_random() % 900) * size;
				for (u32 i = 0; i < size; i++) {
					u8* const t = target + ((di + stop + i) & (BYTES - 1));
					*t = equal ? ~*t : code == 0xae ? a >> 8 * i : source[(si + stop + i) & (BYTES - 1)];
				}
			} else for (u32 i = 0; i < BYTES; i++) target[i] = string_random();
			const u32 op = code | size << 8 | SEG_DS << 12 | equal << 16 | (checked ? AOT_REPEAT_CHECKED : 0) | (wide ? AOT_REPEAT_WIDE : 0);
			u32 words[2];
			int slices = 0;
			for (int translated = 0; translated < 2; translated++) {
				memcpy(memory + FROM, source, BYTES);
				memcpy(to, target, BYTES);
				REGi(0) = a, REGi(1) = count, REGi(2) = 0x200, REGi(6) = si, REGi(7) = di;
				cpu->flags = 2;
				cpu->cc.mask = 0;
				cpu->next_ip = 0;
				cpu->cycle = 1000;
				cpu->repeating = false;
				cpu->ifetch.paddr = 0;
				string_word = 0;
				string_seed = seed;
				int n = 0;
				for (bool more = true; more && n < SLICES; n++) {
					const int budget = sliced ? 1 + string_random() % (sliced == 1 ? 60 : 1500) : 100000;
					StringState now;
					string_slice(translated, op, length, budget, &now);
					more = !now.ip;
					if (!translated) want[n] = now;
					else if (now.cycle != want[n].cycle || now.repeating != want[n].repeating) {
						if (!clocks++) printf("%s size %u count %u budget %d: %ld clocks, %ld with the interpreter\n", strings[k].name, size, count, budget, now.cycle - 1000, want[n].cycle - 1000);
						break;
					} else if (now.cx != want[n].cx || now.si != want[n].si || now.di != want[n].di || now.ax != want[n].ax || now.ip != want[n].ip || now.flags != want[n].flags) {
						if (!others++) printf("%s size %u count %u: cx %x/%x si %x/%x di %x/%x ax %x/%x ip %x/%x flags %x/%x\n", strings[k].name, size, count, now.cx, want[n].cx, now.si, want[n].si, now.di, want[n].di, now.ax, want[n].ax, now.ip, want[n].ip, now.flags, want[n].flags);
						break;
					}
				}
				words[translated] = string_word;
				if (!translated) {
					slices = n;
					memcpy(wanted, to, BYTES);
				} else if (slices == n) others += memcmp(wanted, to, BYTES) || words[0] != words[1];
			}
		}
		bad += differs(strings[k].name, clocks, 0) + differs("registers or memory", others, 0) + differs("strings left to the interpreter", string_handovers > 30, 0);
	}
	cpu->cb = callbacks;
	cpu->repeating = false;
	cpu->flags = 2;
	for (int k = 0; k < 6; k++) set_seg(cpu, k, k == SEG_CS ? CS : 0x1000);
	return bad;
}

static int without_paging(void) {
	int bad = differs("real mode", aot_mode_allows_native(cpu), 1);
	static const u8 codes[] = {POPF, INT, IRET, STI};
	bad += ports("a port in real mode", AOT_CONTINUE);
	bad += fills();
	bad += string_clocks();
	bad += watched();
	bad += half_interrupt() + count_flag_mismatches(codes, 4, 0) + count_flag_mismatches(codes, 4, 0x7000);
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
	int bad = differs("V86", aot_mode_allows_native(cpu), 1);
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
	bad += allowed_ports();
	bad += video_pages();
	bad += flushed();
	bad += count_flag_mismatches(codes, 3, VM | 0x3000) + count_flag_mismatches(codes, 3, VM | 0x7000);
	cpu->flags = VM | 0x3002;
	cpu->next_ip = SHORT - BASE;
	aot_import(cpu, 5);
	native_opcode = INT;
	bad += differs("INT in V86 leaves to the interpreter",
				   run_native(&aot_s, 0) == AOT_INTERP &&
					   aot_s.eip == SHORT - BASE && aot_s.steps == 5,
				   1);
	aot_mode_allows_native(cpu);
	unsigned long long checks = aot_map_checks;
	for (int k = 0; k < 1000; k++) {
		vm_exits++, aot_mode_allows_native(cpu);
	}
	bad += differs("checks of an accepted map in 1000 exits",
				   (int)(aot_map_checks - checks), 0);
	bad += without_stack(POPF) + without_stack(IRET) + without_page();
	for (u32 page = 0x100; page < 0x110; page++) {
		map(page, (page - 0x100) << 12 | MAPPED);
	}
	bad += differs("low memory with A20 off", aot_mode_allows_native(cpu), 1) +
		   differs("a page of the HMA with A20 off", bart_hma_page_ok(cpu, LONG & ~4095), 0);
	for (u32 page = 0x100; page < 0x110; page++) {
		map(page, page << 12 | MAPPED);
	}
	bad += differs("a page of the HMA with A20 on", bart_hma_page_ok(cpu, FAR), 1);
	map(FAR >> 12, (FAR & 0xfffff) | MAPPED);
	bad += differs("a remapped page of the HMA", bart_hma_page_ok(cpu, FAR), 0);
	map(FAR >> 12, FAR | MAPPED);
	return bad;
}

enum { GLOBAL = 0x10000, LOCAL = 0x12000, MOVED = 0x14000, STACKED = 0x16000, OTHER_ROOT = 0x18000, OTHER_PAGES = 0x19000, SLOT = 0x48, TABLE_END = 0x7ff, FRAME_IP = 0x1234 };
enum { AS_BEFORE, OTHER_BITS, TABLE_ENDS = OTHER_BITS + 64, TABLE_ENDS_BEHIND, TABLE_MOVES, TABLE_MOVES_SAME, TABLE_ACROSS, ROOT_CHANGES, ROOT_CHANGES_SAME, PAGE_CHANGES, PAGE_LEFT, PAGE_GONE, PAGE_KEPT, PAGING_TURNS, PRIVILEGE, REAL_MODE = PRIVILEGE + 4, V86_MODE, RIGHTS, TOP_FALLS = RIGHTS + 4, NULL_SELECTOR, OTHER_USE, NESTED, OTHER_WIDTH, FLAT_WANTED, STACK_WRAPS, STACK_WRAPS_SHORT, STACK_ENDS, CHANGES_END };

typedef struct {
	struct I386Segment seg[8];
	u32 r[8], flags, ip, mask, cpl, code16, done;
} Loaded;
static struct tlb_entry tlb_before[4096];
static u32 accepted_used, accepted_cases, accepted_refused, accepted_any;

static void put_descriptor(u32 at, u32 access, u32 base) {
	AOT_M32(memory + at) = base << 16 | 0xffff;
	AOT_M32(memory + at + 4) = (base & 0xff000000) | 0xcf0000 | access << 8 | (base >> 16 & 0xff);
}

static void accepted_start(u32 access, u32 cpl, bool paged, bool local, bool wide) {
	const u32 other = access ^ 0x60;
	memset(aot_accepted, 0, sizeof aot_accepted);
	accepted_any = AOT_SYSTEM_ANY;
	for (u32 page = 0; page < 48; page++) AOT_M32(memory + TABLE + page * 4) = AOT_M32(memory + OTHER_PAGES + page * 4) = page << 12 | MAPPED;
	AOT_M32(memory + DIRECTORY) = TABLE | MAPPED;
	AOT_M32(memory + OTHER_ROOT) = OTHER_PAGES | MAPPED;
	put_descriptor(GLOBAL + SLOT, access, 0x30000);
	put_descriptor(LOCAL + SLOT, access, 0x30000);
	put_descriptor(MOVED + SLOT, other, 0x40000);
	put_descriptor(GLOBAL + SLOT + 4096, access, 0x30000);
	cpu->rom_start = cpu->rom_end = 0;
	cpu->flags = 2;
	cpu->cc.mask = 0;
	cpu->cr3 = DIRECTORY;
	cpu->cr0 = paged ? CR0_PG | 1 : 1;
	cpu->cpl = cpl;
	cpu->code16 = !wide;
	cpu->gdt.base = GLOBAL;
	cpu->gdt.limit = TABLE_END;
	for (int i = 0; i < 8; i++) cpu->seg[i] = decode_segment(i == SEG_CS ? 0x18 | cpl : 0x20 | cpl, 0xffff, i == SEG_CS ? 0xcf9b00 : 0xcf9300);
	cpu->seg[SEG_SS].flags = wide ? cpu->seg[SEG_SS].flags : cpu->seg[SEG_SS].flags & ~SEG_B_BIT;
	cpu->sp_mask = wide ? 0xffffffff : 0xffff;
	cpu->seg[SEG_LDT].base = LOCAL;
	cpu->seg[SEG_LDT].limit = TABLE_END;
	direct_bounds(cpu);
	for (int i = 0; i < 8; i++) seg_bounds(cpu, i);
	for (int i = 0; i < 8; i++) REGi(i) = 0x01010101 * (i + 1);
	REGi(4) = wide ? STACKED - 8 : 0xabcd0000 | (STACKED - 0x10000 + 0x6008);
	tlb_clear(cpu);
	ftlb_flush(cpu);
}

static void accepted_change(int change, bool local, u32* op, u32* sel) {
	const u32 table = local ? LOCAL : GLOBAL, page = table >> 12;
	OptAddr behind;
	u32* const base = local ? &cpu->seg[SEG_LDT].base : &cpu->gdt.base;
	u32* const limit = local ? &cpu->seg[SEG_LDT].limit : &cpu->gdt.limit;
	if (change >= OTHER_BITS && change < OTHER_BITS + 64) memory[table + SLOT + (change - OTHER_BITS) / 8] ^= 1 << (change - OTHER_BITS) % 8;
	else if (change >= PRIVILEGE && change < PRIVILEGE + 4) cpu->cpl = change - PRIVILEGE;
	else if (change >= RIGHTS && change < RIGHTS + 4) *sel = (*sel & ~3u) | (change - RIGHTS);
	else switch (change) {
		case TABLE_ENDS: *limit = SLOT + 6; break;
		case TABLE_ENDS_BEHIND: *limit = SLOT + 7; break;
		case TABLE_MOVES: *base = MOVED; break;
		case TABLE_MOVES_SAME: *base = GLOBAL + 4096; break;
		case TABLE_ACROSS:
			*base = MOVED + 4096 - SLOT - 4;
			memcpy(memory + *base + SLOT, memory + table + SLOT, 8);
			AOT_M32(memory + TABLE + (*base + SLOT + 4 >> 12) * 4) = (MOVED + 8192) | MAPPED;
			tlb_clear(cpu);
			translate_laddr(cpu, &behind, 1, *base, 4, 0);
			break;
		case ROOT_CHANGES:
		case ROOT_CHANGES_SAME:
			AOT_M32(memory + OTHER_PAGES + page * 4) = (change == ROOT_CHANGES ? MOVED : GLOBAL + 4096) | MAPPED;
			cpu->cr3 = OTHER_ROOT;
			tlb_clear(cpu);
			break;
		case PAGE_CHANGES:
		case PAGE_LEFT: AOT_M32(memory + TABLE + page * 4) = MOVED | MAPPED; break;
		case PAGE_GONE:
		case PAGE_KEPT: AOT_M32(memory + TABLE + page * 4) = 0; break;
		case PAGING_TURNS:
			cpu->cr0 ^= CR0_PG;
			direct_bounds(cpu);
			break;
		case REAL_MODE: cpu->cr0 &= ~(CR0_PG | 1), direct_bounds(cpu); break;
		case V86_MODE: cpu->flags |= VM, cpu->cpl = 3; break;
		case TOP_FALLS: cpu->rom_start = 0x20000, cpu->rom_end = 0x30000, direct_bounds(cpu); break;
		case NULL_SELECTOR: *sel &= 3; break;
		case NESTED: cpu->flags |= NT; break;
		case OTHER_WIDTH: cpu->code16 ^= 1; break;
		case FLAT_WANTED: accepted_any = 0; break;
		case STACK_WRAPS:
		case STACK_WRAPS_SHORT:
			cpu->seg[SEG_SS].base = 0x8008;
			if (change == STACK_WRAPS_SHORT) cpu->seg[SEG_SS].limit = 0xffff;
			REGi(4) = 0xfffffffc;
			seg_bounds(cpu, SEG_SS);
			break;
		case STACK_ENDS:
			cpu->seg[SEG_SS].limit = (REGi(4) & cpu->sp_mask) + 1;
			seg_bounds(cpu, SEG_SS);
			break;
		case OTHER_USE: *op = *op == SEG_SS ? SEG_ES : *op < 6 ? SEG_SS : *op; break;
	}
	if (change == PAGE_CHANGES || change == PAGE_GONE || change == PAGING_TURNS || change == REAL_MODE) tlb_clear(cpu);
}

static void accepted_frame(u32 op, u32 sel, u32 flags) {
	const u32 size = op & AOT_SYSTEM_WIDE ? 4 : 2, at = cpu->seg[SEG_SS].base + (REGi(4) & cpu->sp_mask);
	if (op < 6) return;
	memset(memory + at, 0, 20);
	AOT_M32(memory + at) = FRAME_IP * 2;
	AOT_M16(memory + at + size) = sel;
	if (size == 4) AOT_M32(memory + at + 8) = flags;
	else AOT_M16(memory + at + 4) = flags;
}

static u32 accepted_native(u32 op, u32 sel, Loaded* to) {
	AotState* const s = &aot_s;
	aot_cpu = cpu;
	for (int i = 0; i < 8; i++) s->r[i] = REGi(i);
	for (int i = 0; i < 6; i++) aot_segment_out(s, cpu, i);
	aot_flags_in(s, cpu->flags);
	s->eip = FRAME_IP;
	const u32 ret = aot_system(s, op < 6 ? op | accepted_any : op, op < 6 ? sel : 4, 0);
	*to = (Loaded){.flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400), .ip = s->eip, .mask = cpu->sp_mask, .cpl = cpu->cpl, .code16 = cpu->code16, .done = ret != AOT_INTERP};
	memcpy(to->seg, cpu->seg, sizeof to->seg);
	memcpy(to->r, s->r, sizeof to->r);
	for (int i = 0; i < 6; i++) to->done &= s->sel[i] == cpu->seg[i].sel && s->base[i] == cpu->seg[i].base && !memcmp(s->ok[i], cpu->seg[i].ok, sizeof s->ok[i]);
	if (op >= 6 && ret == AOT_CONTINUE) to->done = 2;
	return ret;
}

static void accepted_plain(u32 op, u32 sel, Loaded* to) {
	cpu->next_ip = FRAME_IP;
	bool done;
	if (op < 6) done = load_seg(cpu, op, sel, true) && (op != SEG_SS || (cpu->sp_mask == 0xffff) == cpu->code16) && (accepted_any || cpu->code16 || op > SEG_DS || (!cpu->seg[op].base && cpu->seg[op].limit == 0xffffffff));
	else {
		const u32 what = op & ~AOT_SYSTEM_WIDE;
		done = pmret(cpu, !(op & AOT_SYSTEM_WIDE), what == AOT_SYSTEM_RETURN ? 4 : 0, what == AOT_SYSTEM_IRET);
	}
	refresh_flags(cpu);
	*to = (Loaded){.flags = cpu->flags, .ip = cpu->next_ip, .mask = cpu->sp_mask, .cpl = cpu->cpl, .code16 = cpu->code16, .done = done};
	memcpy(to->seg, cpu->seg, sizeof to->seg);
	for (int i = 0; i < 8; i++) to->r[i] = REGi(i);
}

static bool accepted_try(u32 op, u32 access, u32 cpl, bool paged, bool local, bool wide, u32 flags, int change) {
	static u32 pages[2][48];
	static CPUI386 before;
	u32 sel = SLOT | (local ? 4 : 0) | cpl;
	accepted_start(access, cpl, paged, local, wide);
	accepted_frame(op, sel, 0x202);
	before = *cpu;
	Loaded warm, got, want;
	const bool taken = accepted_native(op, sel, &warm) != AOT_INTERP;
	*cpu = before;
	if (!change && taken) {
		const u32 as = op == SEG_SS ? AOT_AS_STACK : op < 6 ? AOT_AS_DATA : AOT_AS_CODE;
		AotAccepted* const entry = aot_accepted_at(as, sel);
		const u32 real = entry->seg.limit;
		entry->seg.limit = real - 1;
		accepted_native(op, sel, &got);
		accepted_used += got.seg[op < 6 ? op : SEG_CS].limit == real - 1;
		entry->seg.limit = real;
		*cpu = before;
	}
	accepted_change(change, local, &op, &sel);
	accepted_frame(op, sel, flags);
	before = *cpu;
	memcpy(pages[0], memory + TABLE, sizeof *pages);
	memcpy(pages[1], memory + OTHER_PAGES, sizeof *pages);
	memcpy(tlb_before, cpu->tlb.tab, tlb_size * sizeof *cpu->tlb.tab);
	accepted_native(op, sel, &got);
	const bool kept = got.done || (!memcmp(cpu->seg, before.seg, sizeof before.seg) && cpu->cpl == before.cpl && cpu->sp_mask == before.sp_mask && cpu->code16 == before.code16 && cpu->cr2 == before.cr2 && cpu->excno == before.excno && cpu->excerr == before.excerr && got.ip == FRAME_IP);
	*cpu = before;
	memcpy(memory + TABLE, pages[0], sizeof *pages);
	memcpy(memory + OTHER_PAGES, pages[1], sizeof *pages);
	memcpy(cpu->tlb.tab, tlb_before, tlb_size * sizeof *cpu->tlb.tab);
	accepted_plain(op, sel, &want);
	*cpu = before;
	accepted_cases++;
	accepted_refused += !want.done;
	const bool good = kept && got.done == want.done && (!want.done || !memcmp(&got, &want, sizeof got));
	static int shown;
	if (!good && shown++ < 20) printf("accepted before: op %x access %x cpl %u paged %d local %d wide %d flags %x change %d: done %u, expected %u, kept %d\n", op, access, cpl, paged, local, wide, flags, change, got.done, want.done, kept);
	return good;
}

static int accepted_again(void) {
	static const u32 ops[] = {SEG_ES, SEG_SS, SEG_DS, AOT_SYSTEM_RETURN, AOT_SYSTEM_RETURN | AOT_SYSTEM_WIDE, AOT_SYSTEM_IRET, AOT_SYSTEM_IRET | AOT_SYSTEM_WIDE};
	static const u32 flags[] = {0x202, 0x3ed7, 0x102, 0x240002, 0x4002, 0x20202};
	int bad = 0, unused = 0;
	if (!freopen("/dev/null", "w", stderr)) return 1;
	for (u32 k = 0; k < sizeof ops / sizeof *ops; k++) {
		const bool iret = (ops[k] & ~AOT_SYSTEM_WIDE) == AOT_SYSTEM_IRET;
		accepted_used = 0;
		for (u32 access = 0x90; access < 0x100; access += (access & 15) == 15 ? 0x11 : 1)
			for (u32 at = 0; at < 32; at++)
				for (int change = 0; change < CHANGES_END; change = change == OTHER_BITS && (access & 15) != 3 && (access & 15) != 11 ? OTHER_BITS + 32 : change + 1)
					for (u32 f = 0; f < (iret && !change ? sizeof flags / sizeof *flags : 1); f++)
						bad += !accepted_try(ops[k], access, at & 3, at & 4, at & 8, at & 16, flags[f], change);
		unused += !accepted_used;
	}
	printf("accepted before: %d wrong of %u, %u refused, %d operations never short\n", bad, accepted_cases, accepted_refused, unused);
	return bad + unused;
}

int main(void) {
	cpu = cpui386_new(3, (char*)memory, RAM, NULL);
	setup();
	int bad = without_paging() + with_paging() + accepted_again();
	printf("entries: %d wrong\n", bad);
	return bad != 0;
}
