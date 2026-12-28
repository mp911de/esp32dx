#pragma once

static int touches_code(u32 address, u32 n, AotState *s) {
	u32 start = address - s->code_lo + AOT_LO, end = start + n;
	if (!aot_store_overlaps(address, n, s->code_lo, s->code_n)) return 0;
	for (u32 i = 0; i < AOT_RANGES; i++)
		if (start < aot_range[i].hi && end > aot_range[i].lo) return 1;
	return 0;
}
static int rep_touches_code(AotState *s, u32 base, u32 di, u32 n, u32 size) {
	u32 bytes = n * size, start = di;
	if (di + size > 65536 || (s->df < 0 && bytes - size > di) || (s->df >= 0 && di + bytes > 65536))
		return aot_code_store(s, s->code_lo, 1);
	if (s->df < 0) start -= bytes - size;
	return touches_code(base + start, bytes, s) && aot_code_store(s, base + start, bytes);
}
#undef AOT_REP_STORE
#define AOT_REP_STORE rep_touches_code
#undef AOT_SMC
#undef COUNT
#define COUNT(n) ((void)0)
#undef TAIL
#define TAIL(ip, n, count) do { if (unlikely(steps < (count))) { if (steps <= 0) JUMP_OUT(ip); INTERP(ip); } } while (0)
#undef REP_CLOCKS
#define REP_CLOCKS(n, each, shift) (4 + (n) * (each))
#undef REP_FITS
#define REP_FITS(n, each, misaligned) (!(misaligned) && steps >= (s32)(5 + (n) * (each)))
#undef FIP
#define FIP(ip, cc) (fip_ = (ip), fcc_ = (cc), steps--, AOT_NI(1))
#define AOT_SMC(a, n) do { if (touches_code(a, n, s) && aot_code_store(s, a, n)) { steps++; AOT_NI(-1); goto smc; } } while (0)
