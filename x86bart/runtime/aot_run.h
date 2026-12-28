#include "aot_gen.h"
#include "module.h"
#include <string.h>
#if defined(AOT_VERIFY) || defined(AOT_STATS)
#include <stdio.h>
#endif

static AotState aot_s;
#ifdef AOT_PROFILE
#include "esp_cpu.h"
static u32 prof_cyc[8], prof_cnt[8], prof_t0;
#define PROF_IN() u32 prof_t = esp_cpu_get_cycle_count()
#define PROF_OUT(n) (prof_cyc[n] += esp_cpu_get_cycle_count() - prof_t, prof_cnt[n]++)
static u32 prof_at[48], prof_hits[48];
static void prof_note(u32 a)
{
	for (int i = 0; i < 48; i++) if (prof_at[i] == a) { prof_hits[i]++; return; }
	for (int i = 0; i < 48; i++) if (!prof_hits[i]) { prof_at[i] = a; prof_hits[i] = 1; return; }
	for (int i = 0; i < 48; i++) prof_hits[i]--;
}
static void prof_print_and_reset_when_due(void)
{
	u32 now = esp_cpu_get_cycle_count();
	if (now - prof_t0 < 1800000000u) return;
	u32 all = (now - prof_t0) / 1000;
	static const char *const nm[8] = {"native", "load", "store", "movs", "outside", "single", "step", "check"};
	printf("PROF");
	for (int i = 0; i < 8; i++) { printf(" %s %u/1000 n=%u", nm[i], (unsigned)(prof_cyc[i] / all), (unsigned)prof_cnt[i]); prof_cyc[i] = prof_cnt[i] = 0; }
	printf("\nMISS");
	for (int i = 0; i < 48; i++) { if (prof_hits[i] > 50) printf(" %x:%u", (unsigned)prof_at[i], (unsigned)prof_hits[i]); prof_hits[i] = 0; }
	printf("\n");
	prof_t0 = now;
}
#else
#define prof_note(a) ((void)0)
#define PROF_IN() ((void)0)
#define PROF_OUT(n) ((void)0)
#endif
static u32 aot_code_check_epoch = 1;
static bool aot_paged;
static enum { AOT_MAP_UNCHECKED, AOT_MAP_GOOD, AOT_MAP_BAD } aot_map;
static unsigned aot_map_gen, aot_map_exits;
static unsigned long long aot_map_checks, aot_map_bad, aot_faults, aot_smc_exits;
#include "map.h"
static inline bool aot_map_ok(CPUI386 *cpu)
{
#ifdef AOT_NO_MAPCHECK
	return true;
#endif
	if (likely(aot_map == AOT_MAP_GOOD && aot_map_gen == tlb_gen)) return true;
	if (aot_map == AOT_MAP_BAD && aot_map_gen == tlb_gen && aot_map_exits == vm_exits) return false;
	aot_map_gen = tlb_gen; aot_map_exits = vm_exits;
	aot_map_checks++;
	const bool was_good = aot_map == AOT_MAP_GOOD;
	aot_map = aot_paged_ok(cpu) ? AOT_MAP_GOOD : AOT_MAP_BAD;
	if (aot_map == AOT_MAP_BAD) aot_map_bad++;
	if (was_good != (aot_map == AOT_MAP_GOOD)) aot_code_check_epoch++;
	return aot_map == AOT_MAP_GOOD;
}
static bool aot_probe_page_or_fault(CPUI386 *cpu, u32 lin, int size, int write)
{
#ifdef AOT_NO_PAGECHECK
	return true;
#endif
	uword pa;
	if (!translate_lpgno(cpu, write ? 2 : 1, lin >> 12, lin, cpu->cpl, &pa)) { aot_s.fault = 1; aot_faults++; return false; }
	u32 end = lin + size - 1;
	if ((end ^ lin) >> 12 && !translate_lpgno(cpu, write ? 2 : 1, end >> 12, end, cpu->cpl, &pa)) { aot_s.fault = 1; aot_faults++; return false; }
	return true;
}
static u32 aot_seen[MAX_FUNCTIONS];
static inline bool aot_code_is_checked(u32 fn) { return aot_seen[fn] == aot_code_check_epoch; }
static inline void aot_mark_code_checked(u32 fn) { aot_seen[fn] = aot_code_check_epoch; }
enum { AOT_DRIVER_NOT_READY = 0, AOT_DRIVER_READY = 0x44525634 };
static u16 aot_first_reloc[MAX_FUNCTIONS];
#ifdef AOT_STATS
#include <stdlib.h>
u32 aot_stat[16];
static u32 aot_miss[0xA0000], aot_ints[0xA0000];
static uint64_t aot_bytes[16];
static void aot_stats_print(void)
{
	fprintf(stderr, "STATS native calls %u lookups %u interpreted blocks %u interpreted misses %u outside bursts %u changed %u; instructions native %u single %u outside %u\n",
		aot_stat[0], aot_stat[1], aot_stat[2], aot_stat[3], aot_stat[4], aot_stat[5], aot_stat[8], aot_stat[9], aot_stat[10]);
	static const char *const nm[] = {"load", "store", "movs", "stos", "lods", "scan", "movs-video", "movs-slow"};
	for (int i = 0; i < 8; i++) fprintf(stderr, "BYTES %s %llu calls %llu\n", nm[i], (unsigned long long)aot_bytes[i], (unsigned long long)aot_bytes[i + 8]);
	for (int k = 0; k < 2; k++) for (int n = 0; n < 12; n++) { u32 *v = k ? aot_ints : aot_miss, b = 0; for (u32 i = 0; i < 0xA0000; i++) if (v[i] > v[b]) b = i;
		if (v[b]) fprintf(stderr, "%s %05x %u\n", k ? "INTERP" : "MISS", b, v[b]); v[b] = 0; }
}
#define STAT(n) aot_stat[n]++
static void aot_why(const u8 *mem, u32 rs, u32 f) { static u8 seen[MAX_FUNCTIONS]; if (seen[f]) return; seen[f] = 1; u32 row = f, a = aot_range[f].lo; while (mem[a + (rs << 4)] == aot_image[a - AOT_LO]) if (++a == aot_range[row].hi) { if (!(row = aot_range[row].more)) return; a = aot_range[row].lo; } fprintf(stderr, "CHANGED f%u %05x-%05x first %05x now %02x image %02x\n", f, aot_range[row].lo, aot_range[row].hi, a, mem[a + (rs << 4)], aot_image[a - AOT_LO]); }
#define WHY(m, r, f) aot_why(m, r, f)
#define STATN(n, b) (aot_bytes[n] += (b), aot_bytes[(n) + 8]++)
#else
#define STAT(n) ((void)0)
#define WHY(m, r, f) ((void)0)
#define STATN(n, b) ((void)0)
#endif

static u8 *aot_fast_page(CPUI386 *cpu, u32 lin, int size, int write)
{
	const uword cr2 = cpu->cr2, err = cpu->excerr;
	const int no = cpu->excno;
	u8 *p = ftlb_miss(cpu, lin, size, write);
	if (p) return p;
	cpu->cr2 = cr2;
	cpu->excerr = err;
	cpu->excno = no;
	aot_s.fault = 1;
	return NULL;
}

static noinline u32 aot_load(CPUI386 *cpu, u32 lin, int size)
{
	STATN(0, size);
	if (aot_paged) {
		const u8 *p = aot_fast_page(cpu, lin, size, 0);
		return !p ? 0 : size == 1 ? *p : size == 2 ? (u32)(p[0] | p[1] << 8) : (u32)p[0] | (u32)p[1] << 8 | (u32)p[2] << 16 | (u32)p[3] << 24;
	}
	if ((cpu->cr0 & 0x80000000u) && lin >= 0xc0000 && !aot_probe_page_or_fault(cpu, lin, size, 0)) return 0;
	u8 *host;
	uword paddr;
	if (lin - 0xa0000u <= 0x20000u - size && cpu->cb.iomem_read8)
		return size == 1 ? cpu->cb.iomem_read8(cpu->cb.iomem, lin) : size == 2 ? cpu->cb.iomem_read16(cpu->cb.iomem, lin)
				 : cpu->cb.iomem_read32(cpu->cb.iomem, lin);
	int where = fast_where(cpu, lin, size, 0, &host, &paddr);
	if (where == 1)
		return size == 1 ? *host : size == 2 ? (u32)(host[0] | host[1] << 8)
				 : (u32)host[0] | (u32)host[1] << 8 | (u32)host[2] << 16 | (u32)host[3] << 24;
	if (where == 2)
		return fast_io_read(cpu, paddr, size);
	if (size == 1)
		return 0xff;
	size >>= 1;
	return aot_load(cpu, lin, size) | aot_load(cpu, lin + size, size) << (size * 8);
}

static noinline void aot_store(CPUI386 *cpu, u32 lin, int size, u32 v)
{
	STATN(1, size);
	if (aot_paged) {
		u8 *p = aot_fast_page(cpu, lin, size, 1);
		for (int i = 0; p && i < size; i++, v >>= 8) p[i] = v;
		return;
	}
	if ((cpu->cr0 & 0x80000000u) && lin >= 0xc0000 && !aot_probe_page_or_fault(cpu, lin, size, 1)) return;
	u8 *host;
	uword paddr;
	if (lin - 0xa0000u <= 0x20000u - size && cpu->cb.iomem_write8) {
		if (size == 1) cpu->cb.iomem_write8(cpu->cb.iomem, lin, v);
		else if (size == 2) cpu->cb.iomem_write16(cpu->cb.iomem, lin, v);
		else cpu->cb.iomem_write32(cpu->cb.iomem, lin, v);
		return;
	}
	int where = fast_where(cpu, lin, size, 1, &host, &paddr);
	if (where == 1) {
		for (int i = 0; i < size; i++, v >>= 8) host[i] = v;
	} else if (where == 2) {
		fast_io_write(cpu, paddr, size, v);
	} else if (size > 1) {
		size >>= 1;
		aot_store(cpu, lin, size, size == 1 ? v & 0xff : v & 0xffff);
		aot_store(cpu, lin + size, size, v >> (size * 8));
	}
}

static inline u32 aot_load_profiled(CPUI386 *c, u32 a, int n) { PROF_IN(); u32 v = aot_load(c, a, n); PROF_OUT(1); return v; }
static inline void aot_store_profiled(CPUI386 *c, u32 a, int n, u32 v) { PROF_IN(); aot_store(c, a, n, v); PROF_OUT(2); }
static u32 aot_load_for_update(CPUI386 *c, u32 a, int n) { if (aot_paged ? !aot_fast_page(c, a, n, 1) : (c->cr0 & 0x80000000u) && a >= 0xc0000 && !aot_probe_page_or_fault(c, a, n, 1)) return 0; return aot_load_profiled(c, a, n); }
#include "kernel-memory.h"
u32 aot_load_for_update8(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,1,1); return aot_load_for_update(s->cpu, a, 1) & 0xff; }
u32 aot_load_for_update16(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,2,1); return aot_load_for_update(s->cpu, a, 2) & 0xffff; }
u32 aot_load_for_update32(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,4,1); return aot_load_for_update(s->cpu, a, 4); }
u32 aot_ld8(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,1,0); return aot_load_profiled(s->cpu, a, 1) & 0xff; }
u32 aot_ld16(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,2,0); return aot_load_profiled(s->cpu, a, 2) & 0xffff; }
u32 aot_ld32(AotState *s, u32 a) { if (unlikely(kernel_active())) return kernel_read(s,a,4,0); return aot_load_profiled(s->cpu, a, 4); }
void aot_st8(AotState *s, u32 a, u32 v) { if (unlikely(kernel_active())) {kernel_queue_write(s,a,1,v);return;} aot_store_profiled(s->cpu, a, 1, v & 0xff); }
void aot_st16(AotState *s, u32 a, u32 v) { if (unlikely(kernel_active())) {kernel_queue_write(s,a,2,v);return;} aot_store_profiled(s->cpu, a, 2, v & 0xffff); }
void aot_st32(AotState *s, u32 a, u32 v) { if (unlikely(kernel_active())) {kernel_queue_write(s,a,4,v);return;} aot_store_profiled(s->cpu, a, 4, v); }

static u32 aot_get(AotState *s, u32 a, u32 sz)
{
	if (a < 0x9fffc) { u8 *p = s->mem + a; return sz == 1 ? *p : sz == 2 ? AOT_M16(p) : AOT_M32(p); }
	return aot_load(s->cpu, a, sz);
}

static void aot_put(AotState *s, u32 a, u32 sz, u32 v)
{
	if (a < 0x9fffc) { u8 *p = s->mem + a; if (sz == 1) *p = v; else if (sz == 2) AOT_M16(p) = v; else AOT_M32(p) = v; }
	else aot_store(s->cpu, a, sz, v);
}

uint8_t *pc_text_window(void *iomem, uint32_t addr, uint32_t len, int write);

static inline void aot_text_out(u8 *p, const u8 *q, u32 n)
{
	if (((uintptr_t)q & 2) && n) { AOT_M16(p) = AOT_M16(q); p += 8; q += 2; n--; }
	for (; n >= 8; n -= 8, p += 64, q += 16) {
		u32 a = AOT_M32(q), b = AOT_M32(q + 4), c = AOT_M32(q + 8), d = AOT_M32(q + 12);
		AOT_M16(p) = a; AOT_M16(p + 8) = a >> 16; AOT_M16(p + 16) = b; AOT_M16(p + 24) = b >> 16;
		AOT_M16(p + 32) = c; AOT_M16(p + 40) = c >> 16; AOT_M16(p + 48) = d; AOT_M16(p + 56) = d >> 16;
	}
	for (; n; n--, p += 8, q += 2) AOT_M16(p) = AOT_M16(q);
}

static inline void aot_text_in(u8 *q, const u8 *p, u32 n)
{
	for (; n >= 8; n -= 8, p += 64, q += 16) {
		u32 a = AOT_M16(p), b = AOT_M16(p + 8), c = AOT_M16(p + 16), d = AOT_M16(p + 24);
		u32 e = AOT_M16(p + 32), f = AOT_M16(p + 40), g = AOT_M16(p + 48), h = AOT_M16(p + 56);
		AOT_M16(q) = a; AOT_M16(q + 2) = b; AOT_M16(q + 4) = c; AOT_M16(q + 6) = d;
		AOT_M16(q + 8) = e; AOT_M16(q + 10) = f; AOT_M16(q + 12) = g; AOT_M16(q + 14) = h;
	}
	for (; n; n--, p += 8, q += 2) AOT_M16(q) = AOT_M16(p);
}

static u32 aot_nskip, aot_skip[16];
int aot_code_store(AotState *s, u32 a, u32 n)
{
	if (!skip_list_ready) { skip_list_ready = true; for (u32 r = 0; aot_reloc[r] != 0x7fffffffu; r++) if (aot_reloc[r] >> 31 && aot_nskip < 16) aot_skip[aot_nskip++] = aot_reloc[r] & 0x7fffffffu; }
	for (u32 i = 0; i < n; i++) {
		u32 o = a + i - s->code_lo, k = 0;
		if (o >= s->code_n) continue;
		while (k < aot_nskip && aot_skip[k] != o) k++;
		if (k == aot_nskip) { aot_code_check_epoch++; aot_smc_exits++; return 1; }
	}
	return 0;
}
int aot_invalidate_if_range_hits_code(AotState *s, u32 a, u32 n)
{
#ifdef AOT_NO_SMCCHECK
	return 0;
#endif
	if (a + n <= s->code_lo || a >= s->code_lo + s->code_n + n) return 0;
	aot_code_check_epoch++; aot_smc_exits++;
	return 1;
}
static u32 aot_movs_(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz)
{
	CPUI386 *cpu = s->cpu;
	u32 len = n * sz, a = sb + si, d = eb + di;
	STATN(2, len); if (d >= 0xa0000) STATN(6, len); if (d > a && d < a + len) STATN(7, len);
#ifndef AOT_VERIFY_EXACT
	if (s->df > 0 && si + len <= 0x10000 && di + len <= 0x10000 && a + len <= 0xa0000) {
		if (d + len <= 0xa0000) {
			if (d <= a || d >= a + len) { memmove(s->mem + d, s->mem + a, len); return n; }
		} else if (d >= 0xa0000 && d + len <= 0xc0000 && cpu->cb.iomem_write_string &&
			   cpu->cb.iomem_write_string(cpu->cb.iomem, d, s->mem + a, len)) {
			return n;
		} else if (d - 0xa0000 < 0x20000 && !(len & 1)) {
			u8 *p = pc_text_window(cpu->cb.iomem, d, len, 1);
			if (p) {
				const u8 *q = s->mem + a;
				aot_text_out(p, q, len >> 1);
				return n;
			}
		}
	} else if (s->df > 0 && !(len & 1) && si + len <= 0x10000 && di + len <= 0x10000 && a - 0xa0000 < 0x20000 && d + len <= 0xa0000) {
		const u8 *p = pc_text_window(cpu->cb.iomem, a, len, 0);
		if (p) {
			u8 *q = s->mem + d;
			aot_text_in(q, p, len >> 1);
			return n;
		}
	}
#endif
	u32 k = 0;
	for (u32 st = s->df * sz; k < n; k++, si = (si + st) & 0xffff, di = (di + st) & 0xffff) {
		u32 v = aot_get(s, sb + si, sz);
		if (s->fault) break;
		aot_put(s, eb + di, sz, v);
		if (s->fault) break;
	}
	s->done = k;
	return k;
}

u32 aot_movs(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz)
{
	PROF_IN();
	u32 k = aot_movs_(s, sb, si, eb, di, n, sz);
	PROF_OUT(3);
	return k;
}

u32 aot_stos(AotState *s, u32 eb, u32 di, u32 n, u32 sz, u32 v)
{
	u32 len = n * sz, d = eb + di;
	STATN(3, len);
	if (s->df > 0 && di + len <= 0x10000 && d + len <= 0xa0000) {
		u8 *p = s->mem + d;
		if (sz == 1 || (sz == 2 && (v & 0xff) == (v >> 8 & 0xff))) { memset(p, v & 0xff, len); return n; }
		if (sz == 2) { for (u32 k = n; k; k--, p += 2) AOT_M16(p) = v; return n; }
		for (u32 k = n; k; k--, p += 4) AOT_M32(p) = v;
		return n;
	}
	u32 k = 0;
	for (u32 st = s->df * sz; k < n; k++, di = (di + st) & 0xffff) {
		aot_put(s, eb + di, sz, v);
		if (s->fault) break;
	}
	s->done = k;
	return k;
}

u32 aot_lods(AotState *s, u32 sb, u32 si, u32 n, u32 sz)
{
	u32 v = 0, st = s->df * sz;
	STATN(4, n * sz);
	if (s->df > 0 && sz == 2 && si + 2 * n <= 0x10000 && sb + si + 2 * n <= 0xa0000) {
		const u8 *p = s->mem + sb + si;
		for (; n > 16; n -= 16, p += 32) for (u32 i = 0; i < 32; i += 4) (void)*(const volatile aot_u32 *)(p + i);
		for (; n; n--, p += 2) v = *(const volatile aot_u16 *)p;
		return v;
	}
	u32 k = 0;
	for (; k < n; k++, si = (si + st) & 0xffff) { u32 w = aot_get(s, sb + si, sz); if (s->fault) break; v = w; }
	s->done = k;
	return v;
}

static u32 aot_scan_bytes(const u8 *q, const u8 *d, u32 n, int eq, int cmps, u32 *pa, u32 *pb)
{
	const u8 *d0 = d, *end = d + n;
	u32 a = *pa & 0xff, b;
	if (cmps) {
		if (eq) {
			while (end - d >= 16 && !((AOT_M32(d) ^ AOT_M32(q)) | (AOT_M32(d + 4) ^ AOT_M32(q + 4)) | (AOT_M32(d + 8) ^ AOT_M32(q + 8)) | (AOT_M32(d + 12) ^ AOT_M32(q + 12)))) d += 16, q += 16;
			while (end - d >= 4 && AOT_M32(d) == AOT_M32(q)) d += 4, q += 4;
		}
		if (d == end) d--, q--;
		do { a = *q++; b = *d++; } while (d < end && (a == b) == !!eq);
	} else {
		if (!eq) {
			u32 w = a * 0x01010101u, x, y;
			while (end - d >= 8 && (x = AOT_M32(d) ^ w, y = AOT_M32(d + 4) ^ w, !((((x - 0x01010101u) & ~x) | ((y - 0x01010101u) & ~y)) & 0x80808080u))) d += 8;
			while (end - d >= 4 && (x = AOT_M32(d) ^ w, !((x - 0x01010101u) & ~x & 0x80808080u))) d += 4;
			if (d == end) d--;
		}
		do b = *d++; while (d < end && (a == b) == !!eq);
	}
	*pa = a; *pb = b;
	return d - d0;
}

u32 aot_scan(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz, int eq, int cmps, u32 *pa, u32 *pb)
{
	if (sz == 1 && s->df > 0 && di + n <= 0x10000 && eb + di + n <= 0xa0000 && (!cmps || (si + n <= 0x10000 && sb + si + n <= 0xa0000)))
		return aot_scan_bytes(s->mem + sb + si, s->mem + eb + di, n, eq, cmps, pa, pb);
	u32 m = sz == 4 ? 0xffffffffu : (1u << (sz * 8)) - 1, a = *pa & m, b, k = 0, st = s->df * sz;
	u32 pa_ = a, pb_ = 0;
	do {
		u32 x = a;
		if (cmps) { x = aot_get(s, sb + si, sz) & m; if (s->fault) break; si = (si + st) & 0xffff; }
		b = aot_get(s, eb + di, sz) & m;
		if (s->fault) break;
		a = x; pa_ = a; pb_ = b;
		di = (di + st) & 0xffff;
		k++;
	} while (k < n && (a == b) == !!eq);
	*pa = pa_; *pb = pb_;
	s->done = k;
	return k;
}

static void aot_import(CPUI386 *cpu)
{
	AotState *s = &aot_s;
	refresh_flags(cpu);
	cpu->cc.mask = 0;
	for (int i = 0; i < 8; i++)
#ifdef I386_OPT1
		s->r[i] = cpu->gprx[i].r32;
#else
		s->r[i] = cpu->gpr[i];
#endif
	for (int i = 0; i < 6; i++) { s->sel[i] = cpu->seg[i].sel; s->base[i] = cpu->seg[i].base; }
	s->eip = cpu->next_ip;
	s->cc_op = OP_EFLAGS;
	s->cc_src = cpu->flags & FLAGS_;
	s->cc_dst = s->cc_src2 = 0;
	s->eflags = cpu->flags & ~(FLAGS_ | 0x400);
	s->df = cpu->flags & 0x400 ? -1 : 1;
	s->mem = cpu->phys_mem;
	s->cpu = cpu;
	s->irq = &cpu->intr;
	s->idt0 = cpu->idt.base == 0;
	s->flags_mask = cpu->flags_mask;
	s->vm = !!(cpu->flags & VM);
	s->fault = 0;
	s->code_lo = bart_stage != BART_NONE ? AOT_LO + (s->rs << 4) : 0;
	s->code_n = bart_stage != BART_NONE ? AOT_HI - AOT_LO : 0;
}

static void aot_export(CPUI386 *cpu)
{
	AotState *s = &aot_s;
	for (int i = 0; i < 8; i++)
#ifdef I386_OPT1
		cpu->gprx[i].r32 = s->r[i];
#else
		cpu->gpr[i] = s->r[i];
#endif
	for (int i = 0; i < 6; i++)
		if (cpu->seg[i].sel != s->sel[i]) set_seg(cpu, i, s->sel[i]);
	cpu->flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400);
	cpu->cc.mask = 0;
	cpu->next_ip = s->eip;
}

#define AOT_AT(r) ((r) & 0x7fffffffu)
static bool aot_range_row_matches(const u8 *mem, u32 rs, u32 row, u32 *reloc)
{
	u32 o = aot_range[row].lo - AOT_LO, end = aot_range[row].hi - AOT_LO, r = *reloc;
	mem += AOT_LO + (rs << 4);
	for (; AOT_AT(aot_reloc[r]) < end; r++) {
		u32 at = AOT_AT(aot_reloc[r]);
		if (aot_reloc[r] >> 31) {
			if (at < o) continue;
			if (memcmp(mem + o, aot_image + o, at - o)) return false;
			o = at + 1;
			continue;
		}
		if (at + 2 <= o) continue;
		if (at > o && memcmp(mem + o, aot_image + o, at - o)) return false;
		if ((u16)(aot_image[at] + (aot_image[at + 1] << 8) + rs) != (u16)(mem[at] | mem[at + 1] << 8)) return false;
		o = at + 2;
	}
	*reloc = r;
	return o >= end || !memcmp(mem + o, aot_image + o, end - o);
}

static bool aot_same(const u8 *mem, u32 rs, u32 f)
{
	PROF_IN();
	bart_checks++;
	bool r;
	u32 row = f, reloc = aot_first_reloc[f];
	do {
		bart_checked_bytes += aot_range[row].hi - aot_range[row].lo;
		r = aot_range_row_matches(mem, rs, row, &reloc);
		if (!r) bart_reject_ip = aot_range[row].lo;
	} while (r && (row = aot_range[row].more));
	PROF_OUT(7);
	return r;
}

static noinline const AotEntry *aot_search(u32 key)
{
	for (u32 h = (key * 0x9E3779B1u) >> AOT_HASH_SHIFT;; h = (h + 1) & (AOT_HASH_N - 1)) {
		if (aot_hash[h].key == key) return &aot_hash[h];
		if (!aot_hash[h].key) return NULL;
	}
}

static AotEntry aot_recent[64];
static inline const AotEntry *aot_search_cached(u32 key)
{
	AotEntry *c = &aot_recent[(key ^ key >> 5 ^ key >> 16) & 63];
	if (!key) return NULL; if (likely(c->key == key)) return c;
	const AotEntry *e = aot_search(key);
	if (e) *c = *e;
	return e;
}


#include "hma.h"
#include "driver-guard.h"
static inline bool aot_mode_allows_native(CPUI386 *cpu)
{
	if (!(cpu->cr0 & 1)) return !(cpu->cr0 & 0x80000000u) && !(cpu->flags & VM) && cpu->code16;
	return (cpu->flags & VM) && (cpu->flags & 0x3000) == 0x3000 && (!(cpu->cr0 & 0x80000000u) || aot_map_ok(cpu));
}

static noinline void aot_detect(CPUI386 *cpu)
{
	if (!detect_ready) {
		detect_ready = true;
#ifdef AOT_STATS
		atexit(aot_stats_print);
#endif
		for (u32 f = 0, r = 0; f < AOT_FUNCS; f++) {
			if (f && aot_range[f].lo < aot_range[f - 1].lo) r = 0;
			while (AOT_AT(aot_reloc[r]) + 2 <= aot_range[f].lo - AOT_LO) r++;
			aot_first_reloc[f] = r;
		}
	}
	u32 last = 0;
	for (u32 f = 0; f < AOT_FUNCS; f++) {
		u32 seg = aot_segs[f];
		if (seg == last) continue;
		last = seg;
		u32 rs = cpu->seg[1].sel - seg;
		u32 start=AOT_LO+(rs<<4); if (bart->hint.segs[HINT_MODE] == BART_KERNEL && start < 0x100000) continue; if ((start < 0x1000 || start > 0xa0000 - (AOT_HI-AOT_LO)) && !((bart->hint.segs[HINT_MODE] == BART_HMA || bart->hint.segs[HINT_MODE] == BART_KERNEL) && bart_hma_span_ok(cpu, start, AOT_HI-AOT_LO))) continue;
		if (aot_same(cpu->phys_mem, rs, AOT_SIGNATURE)) {
			bart_stage = BART_PLACED;
			aot_s.rs = rs;
			aot_code_check_epoch++;
			return;
		}
	}
}

#include "catalog.h"
#include "scaler.h"
#ifdef AOT_COVER
unsigned long long aot_ni;
static unsigned long long cov_img, cov_low, cov_high, cov_rom, cov_off, cov_vm, cov_mark;
static void cov_print(CPUI386 *cpu)
{
	fprintf(stderr, "COVER cycle %lu native %llu interp-image %llu interp-below %llu interp-above %llu interp-rom %llu before-detect %llu vm %llu\n",
		(unsigned long)cpu->cycle, aot_ni, cov_img, cov_low, cov_high, cov_rom, cov_off, cov_vm);
}
static void cov_one(CPUI386 *cpu)
{
	u32 lin = cpu->seg[1].base + cpu->next_ip, lo = AOT_LO + (aot_s.rs << 4), hi = AOT_HI + (aot_s.rs << 4);
	if (cpu->flags & VM) cov_vm++;
	if (bart_stage != BART_PLACED) cov_off++;
	else if (lin - lo < hi - lo) cov_img++;
	else if (lin < lo) cov_low++;
	else if (lin < 0xa0000) cov_high++;
	else cov_rom++;
	if ((unsigned long)cpu->cycle >> 28 != cov_mark) { cov_mark = (unsigned long)cpu->cycle >> 28; cov_print(cpu); }
}
static bool aot_interpret(CPUI386 *cpu, int n)
{
	unsigned long dl = (unsigned long)cpu->cycle + n;
	while ((long)(dl - cpu->cycle) > 0) {
		cov_one(cpu);
		if (!cpu_exec1(cpu, 1, dl)) return false;
		if (FAST_STOP(cpu, cpu->next_ip)) break;
		if (cpu->stop) break;
		if ((cpu->flags & IF) && cpu->intr) break;
	}
	return true;
}
#define COV_ONE(cpu) cov_one(cpu)
#else
#define aot_interpret fast_exec
#define COV_ONE(cpu) ((void)0)
#endif
#ifdef AOT_VERIFY
#include "aot_verify.h"
#endif
#ifdef BART_PRIMARY_RV32
#include "ne-blocks.h"
#else
#define ne_owns(cpu) false
#define ne_exec(cpu, steps) 0
#define ne_retired() 0ull
enum { ne_checked = 0, ne_mismatch = 0 };
#endif

static inline const AotEntry *aot_validated_entry(CPUI386 *cpu, u32 cs, u32 ip)
{
	if (((cs << 4) + ip - AOT_LO - (aot_s.rs << 4)) >= AOT_HI - AOT_LO) return NULL;
	const AotEntry *e = aot_search_cached((cs - aot_s.rs) << 16 | ip);
	if (!e) return NULL;
    if (bart->hint.segs[HINT_MODE] == BART_KERNEL) {
        unsigned n = e->label >> 12;
        u32 pc = (cs << 4) + ip, offset = pc - bart_watch_lo;
        if (!kernel_active() || cpu->sp_mask != 0xffff || cpu->repeating || bart_watch_lo < 0x100000 ||
            !n || n > AOT_HI-AOT_LO || offset > AOT_HI-AOT_LO-n || cs != cpu->seg[SEG_CS].sel ||
            (cpu->flags & (TF | 0x10000)) || (kernel_state != KERNEL_INTERRUPTS_HELD && (cpu->flags & IF) && cpu->intr) ||
            !bart_hma_span_ok(cpu,pc,n) || memcmp(cpu->phys_mem+pc,aot_image+offset,n))
            return NULL;
        for (int i=0;i<6;i++) {
            if (kernel_canonical(cpu,i)) continue;
            if (!kernel_ignores_descriptors(cpu,aot_image+offset,n)) return NULL;
            break;
        }
        if (cpu->cr0 & CR0_PG)
            for (u32 pg=pc>>12; pg<=(pc+n-1)>>12; pg++)
                if (!bart_hma_page_ok(cpu,pg<<12,true)) return NULL;
        if (cpu->cpl > get_IOPL(cpu) || (!(cpu->cr0 & 1) && cpu->idt.limit < 0x3ff))
            return NULL;
        return e;
    }
    if (bart_watch_lo >= 0x100000 && (cs != cpu->seg[SEG_CS].sel || cpu->sp_mask != 0xffff || cpu->repeating ||
        (cpu->flags & (TF | 0x10000)) || !bart_hma_function_ok(cpu, e->fn))) return NULL;
    if (!aot_code_is_checked(e->fn)) {
		if (!aot_same(cpu->phys_mem, aot_s.rs, e->fn)) { STAT(5); bart_changed++; WHY(cpu->phys_mem, aot_s.rs, e->fn); prof_note(0x1000000 + e->fn); return NULL; }
		aot_mark_code_checked(e->fn);
	}
	return e;
}

static noinline const AotEntry *aot_refresh_and_find_entry(CPUI386 *cpu, long *last_module_cycle)
{
	const u32 cs = cpu->seg[1].sel, ip = cpu->next_ip;
	if (((cs << 4) + ip - AOT_LO - (aot_s.rs << 4)) >= AOT_HI - AOT_LO) return NULL;
#ifdef AOT_KEEP_CHECK
	static u32 writes;
	extern uint32_t i8257_memory_writes;
	if (writes != i8257_memory_writes) { writes = i8257_memory_writes; aot_code_check_epoch++; }
#endif
	if (bart_dirty || (!bart_enabled && (unsigned long)(cpu->cycle - *last_module_cycle)>64)) { bart_dirty=false; aot_code_check_epoch++; }
	*last_module_cycle = cpu->cycle;
	return aot_validated_entry(cpu, cs, ip);
}

typedef enum { AOT_RUN_NATIVE, AOT_INTERPRET_ONE, AOT_INTERPRET_OUTSIDE } AotRunMode;
static inline AotRunMode aot_mode_without_entry(CPUI386 *cpu)
{
	if (kernel_state != KERNEL_INTERRUPTS_HELD && (cpu->seg[1].base + cpu->next_ip - AOT_LO - (aot_s.rs << 4)) >= AOT_HI - AOT_LO) return AOT_INTERPRET_OUTSIDE;
	STAT(3); bart_miss++;
	prof_note(cpu->seg[1].base + cpu->next_ip - (aot_s.rs << 4));
#ifdef AOT_STATS
	aot_miss[(cpu->seg[1].base + cpu->next_ip) % 0xA0000]++;
#endif
	return AOT_INTERPRET_ONE;
}

/* fast_exec, with Wolf3D's own code run natively: 0 fault, 1 done */
static int aot_exec_module(CPUI386 *cpu, int stepcount)
{
	AotState *s = &aot_s;
	if (!aot_mode_allows_native(cpu)) aot_code_check_epoch++;
#ifdef AOT_PROFILE
	prof_print_and_reset_when_due();
#endif
	unsigned long deadline = (unsigned long)cpu->cycle + stepcount;
	int left = stepcount;
	static long last_module_cycle;
	ftlb_check(cpu);
	for (;;) {
		if (ne_owns(cpu)) return 1;
		if (kernel_state == KERNEL_INTERRUPTS_ALLOWED && cpu->intr && (cpu->flags & IF)) return 1;
        if (kernel_state != KERNEL_INTERRUPTS_HELD && unlikely(cpu->next_ip == 0x100 || cpu->seg[SEG_ES].base == cpu->seg[SEG_DS].base) && bart_request_dos_handoff(cpu, cpu->next_ip)) return 1;
		const AotEntry *e = aot_mode_allows_native(cpu) ? aot_refresh_and_find_entry(cpu, &last_module_cycle) : NULL;
		AotRunMode mode = e ? AOT_RUN_NATIVE : aot_mode_without_entry(cpu);
		if (mode == AOT_RUN_NATIVE) {
			aot_import(cpu);
			s->steps = left;
#ifdef AOT_COUNT
			const u32 extra0 = s->extra;
#endif
			u32 f = e->fn, l = e->label, ret;
			for (;;) {
				STAT(0); bart_calls++;
                u32 entry_ip = s->eip;
                int entry_steps = s->steps;
                if (bart->hint.segs[HINT_MODE] == BART_DRIVER) s->next = bart_cpu_allows_driver(cpu) ? AOT_DRIVER_READY : AOT_DRIVER_NOT_READY;
                if (unlikely(kernel_active())) {
                    const KernelStep step = kernel_step(s,aot_fn[f],l);
                    if (step == KERNEL_INTERRUPT) {
                        BartSite site = bart_site(cpu,entry_ip);
                        bool ok = kernel_interrupt(cpu);
                        if (ok) {
                            bart_record_site(BART_HMA,site);
                            insns_native++;
                        }
                        kernel_allow_interrupts();
                        cpu->ifetch.paddr = 0;
                        ftlb_check(cpu);
                        return ok;
                    }
                    ret = step == KERNEL_COMMITTED ? AOT_LEAVE : AOT_INTERP;
                    if (step == KERNEL_COMMITTED) {
                        kernel_state = l & KERNEL_LABEL_SHADOW ? KERNEL_INTERRUPTS_HELD : KERNEL_INTERRUPTS_ALLOWED;
                        if (kernel_state == KERNEL_INTERRUPTS_HELD && !s->steps) {
                            deadline++;
                            left++;
                            s->steps++;
                            entry_steps++;
                        }
                    }
                } else {
#ifdef AOT_VERIFY
                ret = aot_run_verified(cpu, f, l);
#else
				PROF_IN();
				ret = aot_fn[f](s, l);
				PROF_OUT(0);
#endif
                }
				if (bart->hint.segs[HINT_MODE] == BART_DRIVER && ret == AOT_LEAVE && s->steps == entry_steps - 1) bart_dirty = true;
                if (bart_watch_lo >= 0x100000 && ret == AOT_LEAVE && s->steps == entry_steps - 1) bart_record_cpu_site(BART_HMA,cpu,entry_ip);
                if (unlikely(kernel_active())) break;
                if (unlikely(s->steps <= 0) && ret != AOT_INTERP) break;
				if (ret == AOT_CHAIN) {
					f = s->next >> 16; l = s->next & 0xffff;
					if (unlikely(f >= AOT_FUNCS || aot_segs[f] != (u16)(s->sel[1] - s->rs))) break;
					if (bart_watch_lo >= 0x100000 && (s->sel[1] != cpu->seg[SEG_CS].sel || !bart_hma_function_ok(cpu, f))) break;
					if (likely(aot_code_is_checked(f))) continue;
					if (!aot_same(cpu->phys_mem, s->rs, f)) { STAT(5); bart_changed++; WHY(cpu->phys_mem, s->rs, f); prof_note(0x2000000 + f); break; }
					aot_mark_code_checked(f);
					continue;
				}
				if (ret >= AOT_INTERP) break;
				STAT(1);
				if (!(e = aot_validated_entry(cpu, s->sel[1], s->eip))) break;
				f = e->fn; l = e->label;
			}
			aot_export(cpu);
#ifdef AOT_COUNT
			insns_native += (u32)(left - s->steps) - (s->extra - extra0);
#endif
			cpu->cycle = deadline - s->steps;
			left = s->steps;
#ifdef AOT_KEEP_CHECK
			last_module_cycle = cpu->cycle;
#endif
			if (left <= 0) {
				if (ret == AOT_FAULT) { cpu->ip = cpu->next_ip; return 0; }
				if (ret != AOT_INTERP) return 1;
			}
			last_module_cycle = cpu->cycle;
			if (kernel_active() && ret == AOT_LEAVE) {
                if (cpu->stop || (kernel_state == KERNEL_INTERRUPTS_ALLOWED && cpu->intr && (cpu->flags & IF))) return 1;
                continue;
            }
            if (ret == AOT_STOP) return 1;
			if (ret == AOT_FAULT) { cpu->ip = cpu->next_ip; return 0; }
			if (ret == AOT_INTERP) {
				STAT(2); bart_single++;
				prof_note(0x3000000 + cpu->seg[1].base + cpu->next_ip - (s->rs << 4));
#ifdef AOT_STATS
				aot_ints[(cpu->seg[1].base + cpu->next_ip) % 0xA0000]++;
#endif
				mode = AOT_INTERPRET_ONE;
			} else mode = aot_mode_without_entry(cpu);
		}
		if (mode == AOT_INTERPRET_ONE) {
			kernel_allow_interrupts();
			cpu->ifetch.paddr = 0;
			COV_ONE(cpu);
			PROF_IN();
			bool ok = aot_interpret(cpu, 1);
			cpu->ifetch.paddr = 0;
			PROF_OUT(5);
			if (!ok) return 0;
			ftlb_check(cpu);
		} else {
			STAT(4); bart_outside++;
			prof_note(0x4000000 + cpu->seg[1].base + cpu->next_ip);
			PROF_IN();
			fast_stop_lo = AOT_LO + (s->rs << 4);
			fast_stop_n = AOT_HI - AOT_LO;
			bool fused = bart_enabled && bart_moves(cpu,left); bool went = fused || aot_interpret(cpu,left);
			fast_stop_n = 0;
			PROF_OUT(4);
			if (!went) return 0;
			if (handoff.state == HANDOFF_REQUESTED) return 1;
		}
		left = (int)(deadline - cpu->cycle);
		if (cpu->stop || fast_rescheduled || (cpu->intr && (cpu->flags & IF)) || left <= 0) return 1;
		if (bart_stage != BART_PLACED) return aot_interpret(cpu, left);
	}
}

static int aot_exec(CPUI386 *cpu, int stepcount)
{
	PROF_IN();
	bart_update_active_module(cpu);
	static unsigned tick; if(!(tick++ & 63))bart_report();
	unsigned long deadline = cpu->cycle + stepcount;
    int r;
    for (;;) {
        bool windows = ne_owns(cpu);
        if (windows) r = ne_exec(cpu, stepcount);
        else if (bart_is_boot(bart_active)) r = boot_exec(cpu, stepcount);
        else if (bart_stage == BART_PLACED) r = aot_exec_module(cpu, stepcount);
        else r = fast_exec(cpu, stepcount);
        if (!r) break;
        if (handoff.state == HANDOFF_REQUESTED) bart_update_active_module(cpu);
        else if (!windows && !ne_owns(cpu)) break;
        stepcount = (int)(deadline - cpu->cycle);
        if (stepcount <= 0 || cpu->stop || fast_rescheduled || (cpu->intr && (cpu->flags & IF))) break;
    }
	PROF_OUT(6);
	return r;
}
