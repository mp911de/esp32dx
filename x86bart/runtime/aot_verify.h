#include <stdlib.h>
static u32 aot_vn = 0xa0000;
#define AOT_VMEM aot_vn
static u32 aot_fault_ok, aot_fault_bad;
static u32 aot_af_bytes;
static u8 *aot_m0, *aot_m1;
static u32 aot_runs[AOT_FUNCS], aot_bad_runs, aot_good_runs;
static u32 aot_flagdiff[32];
static void aot_summary(void)
{
	u32 fn = 0;
	for (int i = 0; i < AOT_FUNCS; i++) fn += aot_runs[i] != 0;
	fprintf(stderr, "VERIFY undefined-flag pushes %u good %u bad %u functions used %u faults same %u faults different %u map checks %llu map refused %llu code-store exits %llu; flag differences", aot_af_bytes, aot_good_runs, aot_bad_runs, fn, aot_fault_ok, aot_fault_bad, aot_map_checks, aot_map_bad, aot_smc_exits);
	for (int i = 0; i < 32; i++) if (aot_flagdiff[i]) fprintf(stderr, " bit%d:%u", i, aot_flagdiff[i]);
	fprintf(stderr, "\n");
	for (int i = 0; i < AOT_FUNCS; i++) if (aot_runs[i]) fprintf(stderr, "RUNS %05x %04x %u\n", aot_range[i].lo, aot_segs[i], aot_runs[i]);
}
static bool aot_mem_ok(const u8 *mem)
{
	if (!memcmp(mem, aot_m1, AOT_VMEM)) return true;
	int c = 0;
	for (u32 a = 0; a < AOT_VMEM; a++)
		if (mem[a] != aot_m1[a]) { if ((mem[a] ^ aot_m1[a]) & 0x6f || ++c > 2) return false; }
	aot_af_bytes++;
	return true;
}
static u32 aot_verified(CPUI386 *cpu, u32 f, u32 l)
{
	AotState *s = &aot_s;
	if (!aot_m0) { aot_m0 = (malloc)(0x140000); aot_m1 = (malloc)(0x140000); atexit(aot_summary); }
	aot_vn = cpu->cr0 & 0x80000000u ? 0x140000 : 0xa0000;
	u32 n = aot_runs[f]++;
	if (n > 3000 && (n & 255)) return aot_fn[f](s, l);
	s32 budget = s->steps;
	if (n % 3 == 1 && s->steps > 7) s->steps = 7;
	s32 given = s->steps;
	AotState s0 = *s;
	aot_export(cpu);
	memcpy(aot_m0, cpu->phys_mem, AOT_VMEM);
	u32 ret = aot_fn[f](s, l);
	int nex = cpu->excno, nerr = cpu->excerr; u32 ncr2 = cpu->cr2;
	AotState s1 = *s;
	memcpy(aot_m1, cpu->phys_mem, AOT_VMEM);
	memcpy(cpu->phys_mem, aot_m0, AOT_VMEM);
	int max = (given - s1.steps) * 4 + 100000, i;
	u32 want = s1.eflags | aot_cc_all(s1.cc_dst, s1.cc_src, s1.cc_src2, s1.cc_op) | (s1.df & 0x400);
	bool ok = false, rep_fault = false;
	long cyc = cpu->cycle;
	if (cpu->cr0 & 0x80000000u) tlb_clear(cpu);
	for (i = 0; i <= max; i++) {
		if (cpu->seg[1].sel == s1.sel[1] && cpu->next_ip == s1.eip) {
			ok = true;
			for (int k = 0; k < 8; k++)
#ifdef I386_OPT1
				ok &= cpu->gprx[k].r32 == s1.r[k];
#else
				ok &= cpu->gpr[k] == s1.r[k];
#endif
			for (int k = 0; k < 6; k++) ok &= cpu->seg[k].sel == s1.sel[k] && cpu->seg[k].base == s1.base[k];
			if (ok && (i || given == s1.steps || ret == AOT_FAULT || ret == AOT_INTERP)) { if (aot_mem_ok(cpu->phys_mem)) break; }
			ok = false;
		}
		cpu->ifetch.paddr = 0;
		if (ret == AOT_FAULT) { cpu->excno = -1; cpu->excerr = -1; cpu->cr2 = 0; }
		if (!cpu_exec1(cpu, 1, cpu->cycle + 1000000)) {
			if (ret == AOT_FAULT && cpu->seg[1].sel == s1.sel[1] && cpu->ip == s1.eip) {
				bool eq = true;
				for (int k = 0; k < 8; k++) eq &= cpu->gprx[k].r32 == s1.r[k];
				if (eq && aot_mem_ok(cpu->phys_mem)) { ok = true; rep_fault = true; }
				else if (aot_bad_runs < 12) fprintf(stderr, "REPFAULT eq %d ecx %08x edi %08x\n", eq, cpu->gprx[1].r32, cpu->gprx[7].r32);
			}
			break;
		}
		if (cpu->stop) break;
	}
	if (ok && ret == AOT_FAULT) {
		bool r = false;
		if (!rep_fault) { cpu->excno = -1; cpu->excerr = -1; cpu->cr2 = 0; cpu->ifetch.paddr = 0; r = cpu_exec1(cpu, 1, cpu->cycle + 1000000); }
		bool same = !r && cpu->excno == nex && cpu->excerr == nerr && cpu->cr2 == ncr2;
		if (same) aot_fault_ok++; else aot_fault_bad++;
		if (aot_fault_ok + aot_fault_bad <= 40) fprintf(stderr, "NFAULT %04x:%04x f%u.%u native #%d err %x cr2 %08x tiny386 %s #%d err %x cr2 %08x\n", s1.sel[1], s1.eip, f, l, nex, nerr, ncr2, r ? "ran" : "faulted", cpu->excno, cpu->excerr, cpu->cr2);
		if (!same && aot_fault_bad < 12) fprintf(stderr, "BADFAULT %04x:%04x native #%d err %x cr2 %08x tiny386 %s #%d err %x cr2 %08x\n", s1.sel[1], s1.eip, nex, nerr, ncr2, r ? "ran" : "faulted", cpu->excno, cpu->excerr, cpu->cr2);
		if (!same) ok = false;
		cpu->excno = nex; cpu->excerr = nerr; cpu->cr2 = ncr2;
	}
	cpu->cycle = cyc; if (!ok) cpu->stop = CPU_RUNNING;
	refresh_flags(cpu); cpu->cc.mask = 0;
	if (ok) {
		u32 d = cpu->flags ^ want;
		for (int b = 0; b < 32; b++) aot_flagdiff[b] += d >> b & 1;
		static int shown;
		if ((d & 0xfffff & ~(16 | 2048)) && shown++ < 12)
			fprintf(stderr, "FLAGS %04x:%04x f%u.%u ends %04x:%04x native %08x tiny386 %08x op %u\n", s0.sel[1], s0.eip, f, l, s1.sel[1], s1.eip, want, cpu->flags, s1.cc_op);
		aot_good_runs++;
		u32 fl = cpu->flags;
		s->cc_op = OP_EFLAGS; s->cc_src = fl & FLAGS_; s->cc_dst = s->cc_src2 = 0;
	} else {
		if (aot_bad_runs++ < 12) {
			fprintf(stderr, "BAD %04x:%04x f%u.%u ret %u steps %d -> native %04x:%04x", s0.sel[1], s0.eip, f, l, ret, given - s1.steps, s1.sel[1], s1.eip);
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", s1.r[k]);
			fprintf(stderr, "\n   start ");
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", s0.r[k]);
			memcpy(aot_m1 + 0, aot_m1, 1);
			u8 *now = (malloc)(0x140000); memcpy(now, cpu->phys_mem, AOT_VMEM);
			memcpy(cpu->phys_mem, aot_m0, AOT_VMEM);
			AotState keep = *s; *s = s0; aot_export(cpu);
			for (i = 0; i < 4000; i++) {
				if (cpu->seg[1].sel == s1.sel[1] && cpu->next_ip == s1.eip && (i || given == s1.steps)) break;
				cpu->ifetch.paddr = 0;
				if (!cpu_exec1(cpu, 1, cpu->cycle + 1000000) || cpu->stop) break;
			}
			fprintf(stderr, "\n   tiny386 after %d at %04x:%04x", i, cpu->seg[1].sel, cpu->next_ip);
#ifdef I386_OPT1
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", cpu->gprx[k].r32);
#else
			for (int k = 0; k < 8; k++) fprintf(stderr, " %08x", cpu->gpr[k]);
#endif
			int c = 0;
			for (u32 a = 0; a < AOT_VMEM && c < 6; a++) if (cpu->phys_mem[a] != aot_m1[a]) { fprintf(stderr, " [%05x was %02x native %02x tiny %02x]", a, aot_m0[a], aot_m1[a], cpu->phys_mem[a]); c++; }
			fprintf(stderr, "\n");
			*s = keep; (free)(now);
		}
		memcpy(cpu->phys_mem, aot_m0, AOT_VMEM);
		*s = s0; aot_export(cpu);
		s->steps = 1;
		return AOT_INTERP;
	}
	s->steps = budget - (given - s1.steps);
	return ret;
}
