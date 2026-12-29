#include <stdlib.h>
static u32 aot_compared_bytes = 0xa0000;
#define AOT_VMEM aot_compared_bytes
static u32 aot_fault_ok;
static u32 aot_undefined_flag_matches;
static u8 *aot_ram_before, *aot_m1;
static u32 *aot_runs, aot_nruns, aot_bad_runs, aot_good_runs;
static u32 *aot_run_count(u32 f)
{
	if (f >= aot_nruns) {
		const u32 n = (f | 255) + 1;
		aot_runs = (realloc)(aot_runs, n * sizeof *aot_runs);
		if (!aot_runs) { fprintf(stderr, "no memory to count the runs of function %u\n", f); exit(EXIT_FAILURE); }
		memset(aot_runs + aot_nruns, 0, (n - aot_nruns) * sizeof *aot_runs);
		aot_nruns = n;
	}
	return &aot_runs[f];
}
static u32 aot_flagdiff[32];
static enum { AOT_WINDOW_NONE, AOT_WINDOW_WAITING, AOT_WINDOW_VERIFYING, AOT_WINDOW_FINISHED } aot_window;
static void aot_print_and_reset_verify_counts(void)
{ if (!aot_good_runs && !aot_bad_runs) return;
	u32 fn = 0;
	for (u32 i = 0; i < aot_nruns; i++) fn += aot_runs[i] != 0;
	fprintf(stderr, "VERIFY undefined-flag pushes %u good %u bad %u functions used %u faults same %u map checks %llu map refused %llu code-store exits %llu; flag differences", aot_undefined_flag_matches, aot_good_runs, aot_bad_runs, fn, aot_fault_ok, aot_map_checks, aot_map_bad, aot_smc_exits);
	for (int i = 0; i < 32; i++) if (aot_flagdiff[i]) fprintf(stderr, " bit%d:%u", i, aot_flagdiff[i]);
	fprintf(stderr, "\n");
	if (aot_nruns) memset(aot_runs, 0, aot_nruns * sizeof *aot_runs);
	memset(aot_flagdiff, 0, sizeof(aot_flagdiff));
	aot_good_runs = aot_bad_runs = aot_fault_ok = aot_undefined_flag_matches = 0;
	if (aot_window != AOT_WINDOW_NONE) aot_window = AOT_WINDOW_WAITING;
}
#ifdef AOT_VERIFY_EXACT
#include "aot_undef.h"
#ifdef NATIVE_PROGRAMS
#include "aot_io.h"
#endif
#endif
typedef enum { AOT_NO_MATCH, AOT_MATCH_AT_END, AOT_MATCH_AT_FAULT } AotMatch;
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
#ifdef AOT_VERIFY_EXACT
static bool aot_step_sti(CPUI386 *cpu)
{
	if (aot_code_byte(cpu, 0) != 0xfb || get_IOPL(cpu) < cpu->cpl) return false;
	cpu->flags |= IF;
	cpu->next_ip = cpu->code16 ? (cpu->next_ip + 1) & 0xffff : cpu->next_ip + 1;
	cpu->ip = cpu->next_ip;
	insns_interp++;
	cpu->cycle++;
	return true;
}
#endif
static u32 aot_run_verified(CPUI386 *cpu, AotFn *run, u32 f, u32 l)
{
	AotState *s = &aot_s;
#ifdef AOT_VERIFY_EXACT
	static u32 limit;
	static long first_cycle;
	if (!aot_ram_before) {
		const char *calls = getenv("AOT_VERIFY_CALLS");
		limit = calls ? strtoul(calls, NULL, 10) : 0;
		const char *start = getenv("AOT_VERIFY_FROM_CYCLE");
		if (start) {
			char *end;
			first_cycle = strtol(start, &end, 10);
			if (!limit || first_cycle < 0 || end == start || *end) aot_replay_abort("invalid replay window");
			aot_window = AOT_WINDOW_WAITING;
		}
		aot_compared_bytes = cpu->phys_mem_size;
		aot_ram_before = (malloc)(aot_compared_bytes);
		aot_m1 = (malloc)(aot_compared_bytes);
		if (!aot_ram_before || !aot_m1) exit(EXIT_FAILURE);
		atexit(aot_print_and_reset_verify_counts);
	}
	if (aot_compared_bytes != cpu->phys_mem_size) exit(EXIT_FAILURE);
	if (aot_window == AOT_WINDOW_WAITING && cpu->cycle >= first_cycle) {
		aot_window = AOT_WINDOW_VERIFYING;
		fprintf(stderr, "VERIFY-BEGIN cycle %ld function %u\n", (long)cpu->cycle, f);
	}
	if (aot_window == AOT_WINDOW_WAITING || aot_window == AOT_WINDOW_FINISHED) return run(s, l);
#else
	if (!aot_ram_before) { aot_ram_before = (malloc)(0x140000); aot_m1 = (malloc)(0x140000); atexit(aot_print_and_reset_verify_counts); }
	aot_compared_bytes = cpu->cr0 & 0x80000000u ? 0x140000 : 0xa0000;
#endif
	u32 n = (*aot_run_count(f))++;
#ifndef AOT_VERIFY_EXACT
	if (n > 3000 && (n & 255)) return run(s, l);
#endif
	s32 budget = s->steps;
	if (n % 3 == 1 && s->steps > 7) s->steps = 7;
	s32 given = s->steps;
	aot_deadline -= budget - given;
	AotState s0 = *s;
	const u32 extra0 = aot_extra;
	const unsigned long deadline0 = aot_deadline;
	aot_export(cpu);
	memcpy(aot_ram_before, cpu->phys_mem, AOT_VMEM);
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	aot_record_io(cpu);
	static CPUI386 start;
	start = *cpu;
#endif
	u32 ret = run(s, l);
	const s32 used = given - s->steps - (s32)(deadline0 - aot_deadline);
	int nex = cpu->excno, nerr = cpu->excerr; u32 ncr2 = cpu->cr2;
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	const bool broken = used && cpu->repeating;
	*cpu = start;
	aot_replay_io();
#endif
	AotState s1 = *s;
	memcpy(aot_m1, cpu->phys_mem, AOT_VMEM);
	memcpy(cpu->phys_mem, aot_ram_before, AOT_VMEM);
	int max = used * 4 + 100000, i;
#ifdef AOT_VERIFY_EXACT
	max = used - (aot_extra - extra0);
#ifdef NATIVE_PROGRAMS
	max += broken;
#endif
	u32 reference_start = insns_interp;
	aot_undef = 0;
	aot_nsaved = 0;
	if (aot_good_runs && !(aot_good_runs % 1000)) fprintf(stderr, "VERIFY-PROGRESS good %u\n", aot_good_runs);
#endif
	u32 want = s1.eflags | aot_cc_all(s1.cc_dst, s1.cc_src, s1.cc_src2, s1.cc_op) | (s1.df & 0x400);
	AotMatch match = AOT_NO_MATCH;
	long cyc = cpu->cycle;
	if (cpu->cr0 & 0x80000000u) tlb_clear(cpu);
	for (i = 0; i <= max + 1; i++) {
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
			if (same && insns_interp - reference_start == (u32)max && cpu->cycle - cyc == used && aot_mem_ok(cpu->phys_mem)) { match = AOT_MATCH_AT_END; break; }
#else
			if (same && (i || !used || ret == AOT_INTERP)) { if (aot_mem_ok(cpu->phys_mem)) { match = AOT_MATCH_AT_END; break; } }
#endif
		}
#ifdef AOT_VERIFY_EXACT
		if (insns_interp - reference_start >= (u32)max + (ret == AOT_INTERP)) break;
#endif
		cpu->ifetch.paddr = 0;
#ifdef AOT_VERIFY_EXACT
		if (ret == AOT_INTERP && insns_interp - reference_start + 1 == (u32)max && aot_step_sti(cpu)) continue;
		if (!aot_reference_step(cpu)) {
#else
		if (!cpu_exec1(cpu, 1, cpu->cycle + 1000000)) {
#endif
			if (ret == AOT_INTERP && cpu->seg[1].sel == s1.sel[1] && cpu->ip == s1.eip) {
				bool eq = true;
#ifdef AOT_VERIFY_EXACT
				eq = insns_interp - reference_start == (u32)max + 1;
#endif
				for (int k = 0; k < 8; k++) eq &= cpu->gprx[k].r32 == s1.r[k];
				for (int k = 0; k < 6; k++) eq &= cpu->seg[k].sel == s1.sel[k] && cpu->seg[k].base == s1.base[k];
				if (eq && aot_mem_ok(cpu->phys_mem)) { match = AOT_MATCH_AT_FAULT; aot_fault_ok++; }
				else if (aot_bad_runs < 12) fprintf(stderr, "REPFAULT eq %d ecx %08x edi %08x\n", eq, cpu->gprx[1].r32, cpu->gprx[7].r32);
			}
			break;
		}
		if (cpu->stop) break;
	}
	cpu->excno = nex; cpu->excerr = nerr; cpu->cr2 = ncr2;
#if defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS)
	aot_finish_replay_io(cpu);
	aot_wrote = NULL;
#endif
	const long ran = cpu->cycle - cyc;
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
			if (aot_window == AOT_WINDOW_NONE) exit(EXIT_SUCCESS);
			aot_window = AOT_WINDOW_FINISHED;
		}
#endif
		u32 fl = cpu->flags;
		s->cc_op = OP_EFLAGS; s->cc_src = fl & FLAGS_; s->cc_dst = s->cc_src2 = 0;
	} else {
		if (aot_bad_runs++ < 12) {
			fprintf(stderr, "BAD %04x:%04x f%u.%u ret %u steps %d clocks %ld -> native %04x:%04x", s0.sel[1], s0.eip, f, l, ret, used, ran, s1.sel[1], s1.eip);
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
	aot_deadline += budget - given;
	return ret;
}
