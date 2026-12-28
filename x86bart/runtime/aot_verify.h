#include <stdlib.h>
static u32 aot_compared_bytes = 0xa0000;
#define AOT_VMEM aot_compared_bytes
static u32 aot_fault_ok, aot_fault_bad;
static u32 aot_undefined_flag_matches;
static u8 *aot_ram_before, *aot_m1;
static u32 aot_runs[MAX_FUNCTIONS], aot_bad_runs, aot_good_runs;
static u32 aot_flagdiff[32];
static void aot_print_and_reset_verify_counts(void)
{ if (!bart || (!aot_good_runs && !aot_bad_runs)) return;
	u32 fn = 0;
	for (int i = 0; i < AOT_FUNCS; i++) fn += aot_runs[i] != 0;
	fprintf(stderr, "VERIFY undefined-flag pushes %u good %u bad %u functions used %u faults same %u faults different %u map checks %llu map refused %llu code-store exits %llu; flag differences", aot_undefined_flag_matches, aot_good_runs, aot_bad_runs, fn, aot_fault_ok, aot_fault_bad, aot_map_checks, aot_map_bad, aot_smc_exits);
	for (int i = 0; i < 32; i++) if (aot_flagdiff[i]) fprintf(stderr, " bit%d:%u", i, aot_flagdiff[i]);
	fprintf(stderr, "\n");
	for (int i = 0; i < AOT_FUNCS; i++) if (aot_runs[i]) fprintf(stderr, "RUNS %05x %04x %u\n", aot_range[i].lo, aot_segs[i], aot_runs[i]);
	memset(aot_runs, 0, sizeof(aot_runs));
	memset(aot_flagdiff, 0, sizeof(aot_flagdiff));
	aot_good_runs = aot_bad_runs = aot_fault_ok = aot_fault_bad = aot_undefined_flag_matches = 0;
}
#ifdef AOT_VERIFY_EXACT
#include "aot_undef.h"
#ifdef NATIVE_PROGRAMS
#include "aot_io.h"
#endif
#endif
enum { AOT_NO_WINDOW = -1 };
typedef enum { AOT_WINDOW_NONE, AOT_WINDOW_WAITING, AOT_WINDOW_VERIFYING, AOT_WINDOW_FINISHED } AotWindow;
typedef enum { AOT_NO_MATCH, AOT_MATCH_AT_END, AOT_MATCH_AT_FAULT } AotMatch;
#ifdef AOT_VERIFY_EXACT
static AotWindow aot_window(CPUI386 *cpu, long first_cycle, u32 limit)
{
	if (first_cycle <= AOT_NO_WINDOW) return AOT_WINDOW_NONE;
	if (aot_good_runs == limit) return AOT_WINDOW_FINISHED;
	return !aot_good_runs && cpu->cycle < first_cycle ? AOT_WINDOW_WAITING : AOT_WINDOW_VERIFYING;
}
#endif
static bool aot_mem_ok(u8 *mem)
{
#ifdef AOT_VERIFY_EXACT
	return aot_mem_equal(mem, aot_m1);
#else
	if (!memcmp(mem, aot_m1, AOT_VMEM)) return true;
	int c = 0;
	for (u32 a = 0; a < AOT_VMEM; a++)
		if (mem[a] != aot_m1[a]) { if ((mem[a] ^ aot_m1[a]) & 0x6f || ++c > 2) return false; }
	aot_undefined_flag_matches++;
	return true;
#endif
}
static u32 aot_run_verified(CPUI386 *cpu, u32 f, u32 l)
{
	AotState *s = &aot_s;
#ifdef AOT_VERIFY_EXACT
	static u32 limit;
	static long first_cycle = AOT_NO_WINDOW;
	if (!aot_ram_before) {
		const char *calls = getenv("AOT_VERIFY_CALLS");
		limit = calls ? strtoul(calls, NULL, 10) : 0;
		const char *start = getenv("AOT_VERIFY_FROM_CYCLE");
		if (start) {
			char *end;
			first_cycle = strtol(start, &end, 10);
			if (!limit || first_cycle < 0 || end == start || *end) aot_replay_abort("invalid replay window");
		}
		aot_compared_bytes = cpu->phys_mem_size;
		aot_ram_before = (malloc)(aot_compared_bytes);
		aot_m1 = (malloc)(aot_compared_bytes);
		if (!aot_ram_before || !aot_m1) exit(EXIT_FAILURE);
		atexit(aot_print_and_reset_verify_counts);
	}
	if (aot_compared_bytes != cpu->phys_mem_size) exit(EXIT_FAILURE);
	const AotWindow window = aot_window(cpu, first_cycle, limit);
	if (window != AOT_WINDOW_NONE) {
		if (window != AOT_WINDOW_VERIFYING) return aot_fn[f](s, l);
		if (!aot_good_runs) fprintf(stderr, "VERIFY-BEGIN cycle %ld function %u\n", (long)cpu->cycle, f);
	}
#else
	if (!aot_ram_before) { aot_ram_before = (malloc)(0x140000); aot_m1 = (malloc)(0x140000); atexit(aot_print_and_reset_verify_counts); }
	aot_compared_bytes = cpu->cr0 & 0x80000000u ? 0x140000 : 0xa0000;
#endif
	u32 n = aot_runs[f]++;
#ifndef AOT_VERIFY_EXACT
	if (n > 3000 && (n & 255)) return aot_fn[f](s, l);
#endif
	s32 budget = s->steps;
	if (n % 3 == 1 && s->steps > 7) s->steps = 7;
	s32 given = s->steps;
	AotState s0 = *s;
	aot_export(cpu);
	memcpy(aot_ram_before, cpu->phys_mem, AOT_VMEM);
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	aot_record_io(cpu);
	static CPUI386 start;
	start = *cpu;
#endif
	u32 ret = aot_fn[f](s, l);
	int nex = cpu->excno, nerr = cpu->excerr; u32 ncr2 = cpu->cr2;
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	*cpu = start;
	aot_io_mode = AOT_IO_REPLAYING;
#endif
	AotState s1 = *s;
	memcpy(aot_m1, cpu->phys_mem, AOT_VMEM);
	memcpy(cpu->phys_mem, aot_ram_before, AOT_VMEM);
	int max = (given - s1.steps) * 4 + 100000, i;
#ifdef AOT_VERIFY_EXACT
	max = given - s1.steps - (s1.extra - s0.extra);
	u32 reference_start = insns_interp;
	aot_undef = 0;
	aot_nsaved = 0;
	if (aot_good_runs && !(aot_good_runs % 1000)) fprintf(stderr, "VERIFY-PROGRESS good %u\n", aot_good_runs);
#endif
	u32 want = s1.eflags | aot_cc_all(s1.cc_dst, s1.cc_src, s1.cc_src2, s1.cc_op) | (s1.df & 0x400);
	AotMatch match = AOT_NO_MATCH;
	long cyc = cpu->cycle;
	if (cpu->cr0 & 0x80000000u) tlb_clear(cpu);
	for (i = 0; i <= max; i++) {
		if (cpu->seg[1].sel == s1.sel[1] && cpu->next_ip == s1.eip) {
			bool same = true;
			for (int k = 0; k < 8; k++)
#ifdef I386_OPT1
				same &= cpu->gprx[k].r32 == s1.r[k];
#else
				same &= cpu->gpr[k] == s1.r[k];
#endif
			for (int k = 0; k < 6; k++) same &= cpu->seg[k].sel == s1.sel[k] && cpu->seg[k].base == s1.base[k];
#ifdef AOT_VERIFY_EXACT
			if (same && insns_interp - reference_start == (u32)max && aot_mem_ok(cpu->phys_mem)) { match = AOT_MATCH_AT_END; break; }
#else
			if (same && (i || given == s1.steps || ret == AOT_FAULT || ret == AOT_INTERP)) { if (aot_mem_ok(cpu->phys_mem)) { match = AOT_MATCH_AT_END; break; } }
#endif
		}
#ifdef AOT_VERIFY_EXACT
		if (insns_interp - reference_start >= (u32)max) break;
#endif
		cpu->ifetch.paddr = 0;
		if (ret == AOT_FAULT) { cpu->excno = -1; cpu->excerr = -1; cpu->cr2 = 0; }
#ifdef AOT_VERIFY_EXACT
		if (!aot_reference_step(cpu)) {
#else
		if (!cpu_exec1(cpu, 1, cpu->cycle + 1000000)) {
#endif
			if (ret == AOT_FAULT && cpu->seg[1].sel == s1.sel[1] && cpu->ip == s1.eip) {
				bool eq = true;
#ifdef AOT_VERIFY_EXACT
				eq = insns_interp - reference_start == (u32)max;
#endif
				for (int k = 0; k < 8; k++) eq &= cpu->gprx[k].r32 == s1.r[k];
				for (int k = 0; k < 6; k++) eq &= cpu->seg[k].sel == s1.sel[k] && cpu->seg[k].base == s1.base[k];
				if (eq && aot_mem_ok(cpu->phys_mem)) match = AOT_MATCH_AT_FAULT;
				else if (aot_bad_runs < 12) fprintf(stderr, "REPFAULT eq %d ecx %08x edi %08x\n", eq, cpu->gprx[1].r32, cpu->gprx[7].r32);
			}
			break;
		}
		if (cpu->stop) break;
	}
	if (match != AOT_NO_MATCH && ret == AOT_FAULT) {
		bool r = false;
		if (match == AOT_MATCH_AT_END) { cpu->excno = -1; cpu->excerr = -1; cpu->cr2 = 0; cpu->ifetch.paddr = 0; r = cpu_exec1(cpu, 1, cpu->cycle + 1000000); }
		bool same = !r && cpu->excno == nex && cpu->excerr == nerr && cpu->cr2 == ncr2;
		if (same) aot_fault_ok++; else aot_fault_bad++;
		if (aot_fault_ok + aot_fault_bad <= 40) fprintf(stderr, "NFAULT %04x:%04x f%u.%u native #%d err %x cr2 %08x tiny386 %s #%d err %x cr2 %08x\n", s1.sel[1], s1.eip, f, l, nex, nerr, ncr2, r ? "ran" : "faulted", cpu->excno, cpu->excerr, cpu->cr2);
		if (!same && aot_fault_bad < 12) fprintf(stderr, "BADFAULT %04x:%04x native #%d err %x cr2 %08x tiny386 %s #%d err %x cr2 %08x\n", s1.sel[1], s1.eip, nex, nerr, ncr2, r ? "ran" : "faulted", cpu->excno, cpu->excerr, cpu->cr2);
		if (!same) match = AOT_NO_MATCH;
		cpu->excno = nex; cpu->excerr = nerr; cpu->cr2 = ncr2;
	}
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	if (aot_pos != aot_event_count) aot_replay_abort("extra translated I/O");
	cpu->cb = aot_callbacks;
	aot_wrote = NULL;
#endif
	cpu->cycle = cyc; if (match == AOT_NO_MATCH) cpu->stop = CPU_RUNNING;
	refresh_flags(cpu); cpu->cc.mask = 0;
	if (match != AOT_NO_MATCH) {
		u32 d = cpu->flags ^ want;
#ifdef AOT_VERIFY_EXACT
		aot_undef_final += (d & aot_undef) != 0;
		d &= ~aot_undef;
#endif
		for (int b = 0; b < 32; b++) aot_flagdiff[b] += d >> b & 1;
#ifdef AOT_VERIFY_EXACT
		if (d) {
			fprintf(stderr, "Exact flags differ at %04x:%04x, native %08x x86 %08x\n", s0.sel[1], s0.eip, want, cpu->flags);
			aot_bad_runs++;
			exit(EXIT_FAILURE);
		}
#endif
		static int shown;
		if ((d & 0xfffff & ~(16 | 2048)) && shown++ < 12)
			fprintf(stderr, "FLAGS %04x:%04x f%u.%u ends %04x:%04x native %08x tiny386 %08x op %u\n", s0.sel[1], s0.eip, f, l, s1.sel[1], s1.eip, want, cpu->flags, s1.cc_op);
		aot_good_runs++;
#ifdef AOT_VERIFY_EXACT
		if (limit && aot_good_runs >= limit) {
			fprintf(stderr, "VERIFY-LIMIT %u calls reached\n", limit);
			if (window == AOT_WINDOW_NONE) exit(EXIT_SUCCESS);
		}
#endif
		u32 fl = cpu->flags;
		s->cc_op = OP_EFLAGS; s->cc_src = fl & FLAGS_; s->cc_dst = s->cc_src2 = 0;
	} else {
		if (aot_bad_runs++ < 12) {
			fprintf(stderr, "BAD %04x:%04x f%u.%u ret %u steps %d -> native %04x:%04x", s0.sel[1], s0.eip, f, l, ret, given - s1.steps, s1.sel[1], s1.eip);
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", s1.r[k]);
			fprintf(stderr, "\n   start ");
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", s0.r[k]);
			fprintf(stderr, "\n   tiny386 after %d at %04x:%04x", i, cpu->seg[1].sel, cpu->next_ip);
#ifdef I386_OPT1
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", cpu->gprx[k].r32);
#else
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", cpu->gpr[k]);
#endif
			int c = 0;
			for (u32 a = 0; a < AOT_VMEM && c < 6; a++) if (cpu->phys_mem[a] != aot_m1[a]) { fprintf(stderr, " [%05x was %02x native %02x tiny %02x]", a, aot_ram_before[a], aot_m1[a], cpu->phys_mem[a]); c++; }
			fprintf(stderr, "\n");
		}
		exit(EXIT_FAILURE);
	}
	s->steps = budget - (given - s1.steps);
	return ret;
}
