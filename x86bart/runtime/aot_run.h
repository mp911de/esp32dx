#include "aot_gen.h"
#include "aot_system.h"
#include "aot_overlap.h"
#include "module.h"
#include "bartfile.h"
#include "vga.h"
#include <string.h>
#ifdef AOT_VERIFY
#include <stdio.h>
#endif

static union { AotState s; u32 word[BARTFILE_STATE / 4]; } aot_storage;
#define aot_s aot_storage.s
#define AOT_DIRECT_END 0xa0000u
static u32 aot_code_lo, aot_code_n, aot_extra;
static unsigned long aot_deadline;
static CPUI386 *aot_cpu;
static bool aot_refused;
#define AOT_REFUSED(id) (bart.live.refusal = BART_EXIT_##id - BART_EXIT_REFUSED, AOT_INTERP)
#ifdef AOT_PROFILE
#include "esp_cpu.h"
static u32 prof_cyc[8], prof_cnt[8], prof_t0;
#define PROF_IN() u32 prof_t = esp_cpu_get_cycle_count()
#define PROF_OUT(n) (prof_cyc[n] += esp_cpu_get_cycle_count() - prof_t, prof_cnt[n]++)
static void prof_print_and_reset_when_due(void)
{
	u32 now = esp_cpu_get_cycle_count();
	if (now - prof_t0 < 1800000000u) return;
	u32 all = (now - prof_t0) / 1000;
	static const char *const nm[8] = {"native", "load", "store", "movs", "outside", "single", "step", "check"};
	printf("PROF");
	for (int i = 0; i < 8; i++) { printf(" %s %u/1000 n=%u", nm[i], (unsigned)(prof_cyc[i] / all), (unsigned)prof_cnt[i]); prof_cyc[i] = prof_cnt[i] = 0; }
	printf("\n");
	prof_t0 = now;
}
#else
#define PROF_IN() ((void)0)
#define PROF_OUT(n) ((void)0)
#endif
static u32 aot_code_check_epoch = 1;
static bool aot_paged;
#ifdef BART_PRIMARY_RV32
static bool ne_check;
static u32 ne_stores;
static void ne_note(AotState *s, u32 at, u32 size), ne_undo(u32 stores);
#else
enum { ne_check = 0 };
#define ne_note(s, at, size) ((void)0)
#define ne_undo(stores) ((void)0)
enum { ne_stores = 0 };
#endif
static bool program_patches(CPUI386 *cpu, u32 lin, u32 n);
static inline void program_follow(void);
static void program_learn(CPUI386 *cpu, u32 a, u32 n);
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
static bool aot_translates(CPUI386 *cpu, u32 lin, int size, int write)
{
	uword pa;
	u32 end = lin + size - 1;
	return translate_lpgno(cpu, write ? 2 : 1, lin >> 12, lin, cpu->cpl, &pa) &&
		(!((end ^ lin) >> 12) || translate_lpgno(cpu, write ? 2 : 1, end >> 12, end, cpu->cpl, &pa));
}
static bool aot_probe_page_or_fault(CPUI386 *cpu, u32 lin, int size, int write)
{
#ifdef AOT_NO_PAGECHECK
	return true;
#endif
	const uword cr2 = cpu->cr2, err = cpu->excerr;
	const int no = cpu->excno;
	if (aot_translates(cpu, lin, size, write)) return true;
	cpu->cr2 = cr2;
	cpu->excerr = err;
	cpu->excno = no;
	aot_refused = true;
	aot_faults++;
	return false;
}

static u8 *aot_fast_page(CPUI386 *cpu, u32 lin, int size, int write)
{
	const uword cr2 = cpu->cr2, err = cpu->excerr;
	const int no = cpu->excno;
	bart.live.lookups++;
	u8 *p = ftlb_miss(cpu, lin, size, write);
	if (p) return p;
	cpu->cr2 = cr2;
	cpu->excerr = err;
	cpu->excno = no;
	aot_refused = true;
	return NULL;
}

static bool aot_device(CPUI386 *cpu, u32 lin, int size, int write, uword *paddr)
{
	const uword cr2 = cpu->cr2, err = cpu->excerr;
	const int no = cpu->excno;
	*paddr = ne_check ? (uword) -1 : fast_mmio_addr(cpu, lin, size, write);
	cpu->cr2 = cr2;
	cpu->excerr = err;
	cpu->excno = no;
	if (*paddr == (uword) -1) return false;
	aot_refused = false;
	return true;
}

static noinline u32 aot_load(CPUI386 *cpu, u32 lin, int size)
{
	if (aot_paged) {
		uword at;
		const u8 *p = aot_fast_page(cpu, lin, size, 0);
		if (!p && aot_device(cpu, lin, size, 0, &at)) return fast_io_read(cpu, at, size);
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
		return 0;
	size >>= 1;
	return aot_load(cpu, lin, size) | aot_load(cpu, lin + size, size) << (size * 8);
}

static noinline void aot_store(CPUI386 *cpu, u32 lin, int size, u32 v)
{
	if (aot_paged) {
		uword at;
		u8 *p = aot_fast_page(cpu, lin, size, 1);
		if (!p && aot_device(cpu, lin, size, 1, &at)) fast_io_write(cpu, at, size, v);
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
static bool aot_code_repeat(s32 df, u32 base, u32 di, u32 n, u32 size)
{
	program_follow();
	u32 bytes;
	const u32 from = aot_rep_range(df, base, di, n, size, &bytes);
	return program_patches(aot_cpu, from, bytes) && ++aot_smc_exits;
}
static void aot_put(AotState *s, u32 a, u32 sz, u32 v);
static inline bool aot_video(CPUI386 *cpu, u32 a, int n, int write, u32 *at)
{
	const uword page = a >> 12;
	*at = a;
	if (!aot_paged) return a - 0xa0000u <= 0x20000u - n && cpu->cb.iomem_read8;
	*at += FAST_VIDEO(write)->delta;
	return FAST_VIDEO(write)->page == page && (a & 0xfff) <= 0x1000u - n && !ne_check;
}
static u32 aot_status(void) { return aot_refused ? AOT_INTERP : AOT_CONTINUE; }
static u64 aot_read(AotState *s, u32 a, int n)
{
	CPUI386 *cpu = aot_cpu;
	u32 at;
	aot_refused = false;
	if (aot_video(cpu, a, n, 0, &at)) return bart.live.video++, AOT_RESULT(n == 1 ? cpu->cb.iomem_read8(cpu->cb.iomem, at) : n == 2 ? cpu->cb.iomem_read16(cpu->cb.iomem, at) : cpu->cb.iomem_read32(cpu->cb.iomem, at), AOT_CONTINUE);
	const u32 v = aot_load_profiled(aot_cpu, a, n);
	return AOT_RESULT(v, aot_status());
}
static u64 aot_modify(AotState *s, u32 a, int n)
{
	CPUI386 *cpu = aot_cpu;
	aot_refused = false;
	uword at;
	if (aot_paged ? !aot_fast_page(cpu, a, n, 1) && !aot_device(cpu, a, n, 1, &at) : (cpu->cr0 & 0x80000000u) && a >= 0xc0000 && !aot_probe_page_or_fault(cpu, a, n, 1)) return AOT_RESULT(0, AOT_INTERP);
	const u32 v = aot_load_profiled(cpu, a, n);
	return AOT_RESULT(v, aot_status());
}
static bool aot_patches(CPUI386 *cpu, u32 a, u32 n)
{
	program_follow();
	return program_patches(cpu, a, n) && ++aot_smc_exits;
}
static u32 aot_write(AotState *s, u32 a, int n, u32 v)
{
	CPUI386 *cpu = aot_cpu;
	u32 at;
	if (aot_video(cpu, a, n, 1, &at)) {
		bart.live.video++;
		if (n == 1) cpu->cb.iomem_write8(cpu->cb.iomem, at, v);
		else if (n == 2) cpu->cb.iomem_write16(cpu->cb.iomem, at, v);
		else cpu->cb.iomem_write32(cpu->cb.iomem, at, v);
		return AOT_CONTINUE;
	}
	if (aot_patches(cpu, a, n)) return AOT_REFUSED(REFUSED_CODE);
	if (a < s->ram_end && !bart_page_is_watched(a)) aot_fast_page(cpu, a, n, 1);
	aot_refused = false;
	if (a < s->ram_end) aot_put(s, a, n, v);
	else aot_store_profiled(aot_cpu, a, n, v);
	const u32 status = aot_status();
	if (status == AOT_CONTINUE) program_learn(aot_cpu, a, n);
	return status;
}
u64 aot_read8(AotState *s, u32 a) { return aot_read(s, a, 1); }
u64 aot_read16(AotState *s, u32 a) { return aot_read(s, a, 2); }
u64 aot_read32(AotState *s, u32 a) { return aot_read(s, a, 4); }
u64 aot_modify8(AotState *s, u32 a) { return aot_modify(s, a, 1); }
u64 aot_modify16(AotState *s, u32 a) { return aot_modify(s, a, 2); }
u64 aot_modify32(AotState *s, u32 a) { return aot_modify(s, a, 4); }
u32 aot_write8(AotState *s, u32 a, u32 v) { return aot_write(s, a, 1, v & 0xff); }
u32 aot_write16(AotState *s, u32 a, u32 v) { return aot_write(s, a, 2, v & 0xffff); }
u32 aot_write32(AotState *s, u32 a, u32 v) { return aot_write(s, a, 4, v); }

static u32 aot_get(AotState *s, u32 a, u32 sz)
{
	if (a < s->ram_end) { u8 *p = s->mem + a; return sz == 1 ? *p : sz == 2 ? AOT_M16(p) : AOT_M32(p); }
	return aot_load(aot_cpu, a, sz);
}

static u32 bart_code_marks;
static void aot_wrote_code(u32 at, u32 bytes)
{
	if (likely(!bart_code_watch)) return;
	for (u32 to = at + bytes, next; at < to; at = next) {
		next = (at | 4095) + 1 < to ? (at | 4095) + 1 : to;
		if (bart_page_is_watched(at)) bart_mark_code_page_dirty(at, next);
	}
}

static u32 aot_store_from(const AotState *s, u32 lo, u32 n)
{
	for (u32 at = 0, pages; bart_code_watch && at < s->ram_end >> 12; at += 4) {
		memcpy(&pages, bart_code_page + at, 4);
		if (pages) return s->ram_end;
	}
	return !n ? 0 : lo + n < s->ram_end ? lo + n : s->ram_end;
}

static void aot_put(AotState *s, u32 a, u32 sz, u32 v)
{
	if (a < s->ram_end) { u8 *p = s->mem + a; aot_wrote_code(a, sz); if (sz == 1) *p = v; else if (sz == 2) AOT_M16(p) = v; else AOT_M32(p) = v; }
	else aot_store(aot_cpu, a, sz, v);
}

VgaWindow *pc_video_window(void *iomem);
uint8_t *pc_text_window(void *iomem, uint32_t addr, uint32_t len, int write);
struct VGAState *pc_vga(void *io, const GuestClock **clock);
uint32_t vga_ioport_read(struct VGAState *vga, uint32_t port);
void vga_ioport_write(struct VGAState *vga, uint32_t port, uint32_t value);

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

static u32 aot_movs_(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz)
{
	CPUI386 *cpu = aot_cpu;
	u32 len = n * sz, a = sb + si, d = eb + di;
#ifndef AOT_VERIFY_EXACT
	if (s->df > 0 && si + len <= 0x10000 && di + len <= 0x10000 && a + len <= 0xa0000) {
		if (d + len <= 0xa0000) {
			if (d <= a || d >= a + len) { aot_wrote_code(d, len); memmove(s->mem + d, s->mem + a, len); return n; }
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
			aot_wrote_code(d, len);
			aot_text_in(q, p, len >> 1);
			return n;
		}
	}
#endif
	u32 k = 0;
	for (u32 st = s->df * sz; k < n; k++, si = (si + st) & 0xffff, di = (di + st) & 0xffff) {
		u32 v = aot_get(s, sb + si, sz);
		if (aot_refused) break;
		aot_put(s, eb + di, sz, v);
		if (aot_refused) break;
	}
	return k;
}

static u32 aot_movs(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz)
{
	PROF_IN();
	u32 k = aot_movs_(s, sb, si, eb, di, n, sz);
	PROF_OUT(3);
	return k;
}

static bool aot_stos_video(u32 d, u32 len, u32 sz, u32 v)
{
#ifndef AOT_VERIFY_EXACT
	CPUI386 *cpu = aot_cpu;
	if (sz == 1) v = (v & 0xff) * 0x0101;
	if (sz < 4) v = (v & 0xffff) * 0x10001;
	u8 *p = sz > 1 ? pc_text_window(cpu->cb.iomem, d, len, 1) : NULL;
	if (p) {
		for (u32 k = len >> 1; k; k--, p += 8, v = v >> 16 | v << 16) AOT_M16(p) = v;
		return true;
	}
	return v == (v & 0xff) * 0x01010101u && cpu->cb.iomem_fill && cpu->cb.iomem_fill(cpu->cb.iomem, d, v, len);
#else
	return false;
#endif
}

static u32 aot_stos(AotState *s, u32 eb, u32 di, u32 n, u32 sz, u32 v)
{
	u32 len = n * sz, d = eb + di;
	if (s->df > 0 && di + len <= 0x10000 && d + len <= 0xa0000) {
		u8 *p = s->mem + d;
		aot_wrote_code(d, len);
		if (sz == 1 || (sz == 2 && (v & 0xff) == (v >> 8 & 0xff))) { memset(p, v & 0xff, len); return n; }
		if (sz == 2) { for (u32 k = n; k; k--, p += 2) AOT_M16(p) = v; return n; }
		for (u32 k = n; k; k--, p += 4) AOT_M32(p) = v;
		return n;
	}
	if (s->df > 0 && di + len <= 0x10000 && d >= 0xa0000 && d + len <= 0xc0000 && aot_stos_video(d, len, sz, v)) return n;
	u32 k = 0;
	for (u32 st = s->df * sz; k < n; k++, di = (di + st) & 0xffff) {
		aot_put(s, eb + di, sz, v);
		if (aot_refused) break;
	}
	return k;
}

static u32 aot_lods(AotState *s, u32 sb, u32 si, u32 n, u32 sz, u32 *v)
{
	u32 st = s->df * sz, k = 0;
	if (s->df > 0 && sz == 2 && si + 2 * n <= 0x10000 && sb + si + 2 * n <= 0xa0000) {
		const u8 *p = s->mem + sb + si;
		for (; n - k > 16; k += 16, p += 32) for (u32 i = 0; i < 32; i += 4) (void)*(const volatile aot_u32 *)(p + i);
		for (; k < n; k++, p += 2) *v = *(const volatile aot_u16 *)p;
		return n;
	}
	for (; k < n; k++, si = (si + st) & 0xffff) { u32 w = aot_get(s, sb + si, sz); if (aot_refused) break; *v = w; }
	return k;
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

static u32 aot_scan(AotState *s, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz, int eq, int cmps, u32 *pa, u32 *pb)
{
	if (sz == 1 && s->df > 0 && di + n <= 0x10000 && eb + di + n <= 0xa0000 && (!cmps || (si + n <= 0x10000 && sb + si + n <= 0xa0000)))
		return aot_scan_bytes(s->mem + sb + si, s->mem + eb + di, n, eq, cmps, pa, pb);
	u32 m = sz == 4 ? 0xffffffffu : (1u << (sz * 8)) - 1, a = *pa & m, b, k = 0, st = s->df * sz;
	u32 pa_ = a, pb_ = 0;
	do {
		u32 x = a;
		if (cmps) { x = aot_get(s, sb + si, sz) & m; if (aot_refused) break; si = (si + st) & 0xffff; }
		b = aot_get(s, eb + di, sz) & m;
		if (aot_refused) break;
		a = x; pa_ = a; pb_ = b;
		di = (di + st) & 0xffff;
		k++;
	} while (k < n && (a == b) == !!eq);
	*pa = pa_; *pb = pb_;
	return k;
}

static u32 aot_string_span(const AotState *s, u32 segment, u32 wr, u32 off, u32 size, u32 mask)
{
	u32 top = s->ok[segment][wr][size >> 1];
	const u32 lin = s->base[segment] + off;
	if (top > mask - (size - 1)) top = mask - (size - 1) + 1;
	if (off >= top) return 0;
	const u32 room = s->df > 0 ? 1 + (top - off - 1) / size : 1 + off / size;
	const u32 page = (lin & 4095) + size > 4096 ? 1 : s->df > 0 ? (4096 - (lin & 4095)) / size : 1 + (lin & 4095) / size;
	return page < room ? page : room;
}

static bool aot_string_reach(CPUI386 *cpu, u32 lin, u32 size, u32 wr)
{
	const u32 end = lin + size - 1;
	uword io;
	if (!((lin ^ end) >> 12)) return aot_fast_page(cpu, lin, size, wr) || aot_device(cpu, lin, size, wr, &io);
	if (!aot_fast_page(cpu, lin, 1, wr) || !aot_fast_page(cpu, end, 1, wr)) return false;
	return !wr || !aot_patches(cpu, end & ~4095u, (end & 4095) + 1);
}

static u32 aot_string_load(CPUI386 *cpu, u32 lin, u32 size)
{
	u32 v = 0;
	if (!((lin ^ (lin + size - 1)) >> 12)) return aot_load(cpu, lin, size);
	for (u32 i = 0; i < size; i++) v |= (*aot_fast_page(cpu, lin + i, 1, 0) & 0xffu) << 8 * i;
	return v;
}

static void aot_string_store(CPUI386 *cpu, u32 lin, u32 size, u32 v)
{
	if (!((lin ^ (lin + size - 1)) >> 12)) { aot_store(cpu, lin, size, v); return; }
	for (u32 i = 0; i < size; i++) *aot_fast_page(cpu, lin + i, 1, 1) = v >> 8 * i;
}

static u32 aot_cell(const u8 *p, u32 size) { return size == 1 ? *p : size == 2 ? AOT_M16(p) : AOT_M32(p); }
static void aot_cell_put(u8 *p, u32 size, u32 v) { if (size == 1) *p = v; else if (size == 2) AOT_M16(p) = v; else AOT_M32(p) = v; }

static bool aot_string_video(AotState *s, const u8 *p, u32 lin, u32 bytes, u32 size, u32 v)
{
#ifndef AOT_VERIFY_EXACT
	CPUI386 *cpu = aot_cpu;
	uword at;
	if (s->df < 0 || !aot_device(cpu, lin, bytes, 1, &at) || at < 0xa0000 || at + bytes > 0xc0000) return false;
	return p ? cpu->cb.iomem_write_string && cpu->cb.iomem_write_string(cpu->cb.iomem, at, (u8 *)p, bytes) : aot_stos_video(at, bytes, size, v);
#else
	return false;
#endif
}

static u32 aot_string_each(u32 kind) { return 0x85509400u >> ((kind >> 1 & 7) * 4) & 15; }

static u32 aot_string_odd(u32 kind, u32 size, u32 from, u32 to)
{
	return kind == 0xa4 && (from | to) & (size - 1) ? size << 4 | (to & 3) << 2 | (from & 3) : 0;
}

static u32 aot_string_splits(u32 at, u32 size, u32 n)
{
	if (!(at & (size - 1))) return 0;
	return size == 4 ? n : (n + (at >> 1)) / 2;
}

static noinline u32 aot_string_odd_clocks(u32 odd, u32 n)
{
	return 2 * (aot_string_splits(odd & 3, odd >> 4, n) + aot_string_splits(odd >> 2 & 3, odd >> 4, n));
}

static inline u32 aot_string_clocks(u32 each, u32 odd, u32 n)
{
	return n * each + (unlikely(odd) ? aot_string_odd_clocks(odd, n) : 0);
}

static noinline u32 aot_string_part(u32 each, u32 odd, u32 left, s32 clocks)
{
	if (ne_check || left <= 1) return left;
	if (clocks <= 0) return 1;
	u32 n = 2 * ((u32)(clocks - 1) / aot_string_clocks(each, odd, 2));
	while (n < left && aot_string_clocks(each, odd, n) < (u32)clocks) n++;
	return n;
}

static inline u32 aot_string_rounds(u32 each, u32 odd, u32 left, s32 clocks)
{
#ifndef AOT_VERIFY_EXACT
	if (unlikely(left >> 24 || (s32)aot_string_clocks(each, odd, left) > clocks)) return aot_string_part(each, odd, left, clocks);
#endif
	return left;
}

static u32 aot_string_lead(void) { return aot_cpu->repeating ? 0 : REP_LEAD; }

static inline u32 aot_string_done(AotState *s, u32 clocks, bool finished)
{
	aot_extra += clocks - finished;
	s->steps -= clocks;
	aot_cpu->repeating = !finished;
	return finished ? AOT_CONTINUE : AOT_REFUSED(REFUSED_STRING);
}

static u32 aot_repeat_checked(AotState *s, u32 op)
{
	CPUI386 *cpu = aot_cpu;
	const u32 kind = op & 0xff, size = op >> 8 & 15, segment = op >> 12 & 15, mask = op & AOT_REPEAT_WIDE ? ~0u : 0xffff;
	const u32 cell = size == 4 ? ~0u : (1u << size * 8) - 1, step = s->df * size;
	const bool reads = kind != 0xaa && kind != 0xae, second = kind != 0xac, writes = kind == 0xa4 || kind == 0xaa, compare = kind == 0xa6 || kind == 0xae;
	const bool equal = op >> 16 & 1;
	u32 left = s->r[1] & mask, si = s->r[6] & mask, di = s->r[7] & mask, a = s->r[0] & cell, b = 0, done = 0;
	const u32 stores = ne_stores, each = aot_string_each(kind), odd = aot_string_odd(kind, size, s->base[segment] + si, s->base[0] + di), lead = aot_string_lead();
	const u32 most = aot_string_rounds(each, odd, left, s->steps - (s32)lead);
	bool stop = false;
	aot_refused = false;
	while (done < most && !stop) {
		const u32 from = s->base[segment] + si, to = s->base[0] + di;
		u32 n = most - done, span;
		const u8 *p = NULL;
		u8 *d = NULL;
		if (reads) { if (!(span = aot_string_span(s, segment, 0, si, size, mask))) break; if (span < n) n = span; }
		if (second) { if (!(span = aot_string_span(s, 0, writes, di, size, mask))) break; if (span < n) n = span; }
		const u32 back = s->df < 0 ? (n - 1) * size : 0, bytes = n * size;
		if (writes && aot_patches(cpu, to - back, (to & 4095) + size > 4096 ? 4096 - (to & 4095) : bytes)) break;
		if (reads) p = aot_fast_page(cpu, from - back, bytes, 0);
		if (second) d = aot_fast_page(cpu, to - back, bytes, writes);
		aot_refused = false;
		if (ne_check && writes && d) for (u32 i = 0; i < bytes; i += 4) ne_note(s, to - back + i, bytes - i < 4 ? bytes - i : 4);
		if ((reads && !p) || (second && !d)) {
			if (writes && (p || !reads) && aot_string_video(s, p, to, bytes, size, a)) goto next;
			n = 1;
			if (reads && !aot_string_reach(cpu, from, size, 0)) break;
			if (second && !aot_string_reach(cpu, to, size, writes)) break;
			if (ne_check && writes) for (u32 i = 0; i < size; i++) ne_note(s, to + i, 1);
			if (reads) a = aot_string_load(cpu, from, size);
			if (writes) aot_string_store(cpu, to, size, a);
			else if (second) b = aot_string_load(cpu, to, size);
			stop = compare && (a == b) != equal;
			goto next;
		}
		p = p ? p + back : p;
		d = d ? d + back : d;
		if (kind == 0xa4) {
			if (s->df > 0 && (d + bytes <= p || p + bytes <= d)) memcpy(d, p, bytes);
			else for (u32 i = 0; i < n; i++) aot_cell_put(d + (s32)(i * step), size, aot_cell(p + (s32)(i * step), size));
		} else if (kind == 0xaa) {
			if (s->df > 0 && a == (a & 0xff) * (cell / 0xff)) memset(d, a & 0xff, bytes);
			else for (u32 i = 0; i < n; i++) aot_cell_put(d + (s32)(i * step), size, a);
		} else if (kind == 0xac) a = aot_cell(p + (s32)((n - 1) * step), size);
		else if (size == 1 && s->df > 0) {
			n = aot_scan_bytes(p, d, n, equal, kind == 0xa6, &a, &b);
			stop = (a == b) != equal;
		} else {
			u32 i = 0;
			do {
				if (reads) a = aot_cell(p + (s32)(i * step), size);
				b = aot_cell(d + (s32)(i * step), size);
				stop = (a == b) != equal;
			} while (++i < n && !stop);
			n = i;
		}
next:
		si = (si + n * step) & mask;
		di = (di + n * step) & mask;
		left -= n;
		done += n;
	}
	const bool finished = !left || stop;
	if (ne_check && !finished) ne_undo(stores);
	if (!finished && (ne_check || !done)) return AOT_REFUSED(REFUSED_STRING);
	if (reads) s->r[6] = (s->r[6] & ~mask) | si;
	if (second) s->r[7] = (s->r[7] & ~mask) | di;
	s->r[1] = (s->r[1] & ~mask) | left;
	if (kind == 0xac && done) s->r[0] = (s->r[0] & ~cell) | a;
	if (compare && done) { s->cc_dst = a - b; s->cc_src = b; s->cc_op = OP_SUB + (size >> 1); }
	return aot_string_done(s, lead + aot_string_clocks(each, odd, done), finished);
}

static u32 aot_repeat_port(AotState *s, u32 op);
static void aot_low(u32 *r, u32 v) { *r = (*r & ~0xffffu) | (v & 0xffff); }
u32 aot_repeat(AotState *s, u32 op)
{
	const u32 kind = op & 0xff, size = op >> 8 & 15, src = s->base[op >> 12 & 15], es = s->base[0], count = s->r[1] & 0xffff;
	const u32 si = s->r[6] & 0xffff, di = s->r[7] & 0xffff, mask = size == 4 ? ~0u : (1u << size * 8) - 1;
	const bool compare = kind == 0xa6 || kind == 0xae;
	u32 a = s->r[0], b = 0, k = 0;
	if ((kind & ~2u) == 0x6c) return aot_repeat_port(s, op);
	if (op & (AOT_REPEAT_CHECKED | AOT_REPEAT_WIDE) || (aot_paged && aot_code_n)) return aot_repeat_checked(s, op);
	const u32 each = aot_string_each(kind), odd = aot_string_odd(kind, size, src + si, es + di), lead = aot_string_lead(), n = aot_string_rounds(each, odd, count, s->steps - (s32)lead);
	if (aot_paged) return AOT_REFUSED(REFUSED_STRING);
	if (n && (kind == 0xa4 || kind == 0xaa) && aot_code_repeat(s->df, es, di, n, size)) return AOT_REFUSED(REFUSED_CODE);
	aot_refused = false;
	if (n) switch (kind) {
	case 0xa4: k = aot_movs(s, src, si, es, di, n, size); break;
	case 0xaa: k = aot_stos(s, es, di, n, size, a); break;
	case 0xac: k = aot_lods(s, src, si, n, size, &a); break;
	default: k = aot_scan(s, src, si, es, di, n, size, op >> 16 & 1, kind == 0xa6, &a, &b); break;
	}
	const u32 step = s->df * k * size, status = aot_status();
	const bool finished = k == count || (compare && k && (a == b) != (op >> 16 & 1));
	if (!finished && !k) return AOT_REFUSED(REFUSED_STRING);
	if (kind != 0xaa && kind != 0xae) aot_low(&s->r[6], si + step);
	if (kind != 0xac) aot_low(&s->r[7], di + step);
	aot_low(&s->r[1], count - k);
	if (kind == 0xac && k) s->r[0] = (s->r[0] & ~mask) | (a & mask);
	if (compare && k) { s->cc_dst = a - b; s->cc_src = b; s->cc_op = OP_SUB + (size >> 1); }
	return aot_string_done(s, lead + aot_string_clocks(each, odd, k), finished) == AOT_INTERP ? AOT_INTERP : status;
}

static bool aot_waiting(const AotState *s)
{
	const CPUI386 *cpu = aot_cpu;
	return cpu->stop || (cpu->intr && (s->eflags & IF));
}

u32 aot_set_flags(AotState *s, u32 flags)
{
	const CPUI386 *cpu = aot_cpu;
	if (cpu->flags & VM) flags = (flags & ~0x3000u) | (s->eflags & 0x3000);
	flags = ((s->eflags & 0xffff0000u) | (flags & 0xffff)) & cpu->flags_mask;
	s->cc_op = OP_EFLAGS;
	s->cc_src = flags & FLAGS_;
	s->df = flags & 0x400 ? -1 : 1;
	s->eflags = (flags & ~(FLAGS_ | 0x400)) | 2;
	return aot_waiting(s) ? AOT_LEAVE : AOT_CONTINUE;
}

static bool aot_reaches(CPUI386 *cpu, u32 lin, u32 size, u32 write)
{
	uword at;
	if (aot_video(cpu, lin, size, write, &at)) return true;
	if (write && aot_patches(cpu, lin, size)) return false;
	if (aot_paged) return aot_fast_page(cpu, lin, size, write) || aot_device(cpu, lin, size, write, &at);
	return !(cpu->cr0 & 0x80000000u) || lin < 0xc0000 || aot_probe_page_or_fault(cpu, lin, size, write);
}

static bool aot_stack(const AotState *s, u32 top, u32 count, u32 size, u32 write)
{
	CPUI386 *cpu = aot_cpu;
	const u32 mask = cpu->sp_mask, bytes = count * size;
	const u32 low = (top - bytes) & mask, high = low + bytes - size, end = s->ok[SEG_SS][write][size >> 1], lin = s->base[SEG_SS] + low;
	bool good = high <= mask && low < end && high < end && (lin & 4095) + bytes <= 4096;
	if (good && aot_reaches(cpu, lin, bytes, write)) return true;
	good = true;
	for (u32 i = 0; i < count && good; i++) {
		const u32 at = (low + i * size) & mask;
		good = at < end && aot_reaches(cpu, s->base[SEG_SS] + at, size, write);
	}
	aot_refused = false;
	return good;
}

static bool aot_room(const AotState *s, u32 what, u32 bytes)
{
	const u32 pushes = what & 0xff, size = what >> 8 & 15, copies = what >> 16;
	return aot_stack(s, s->r[4], pushes, size, 1) && aot_stack(s, s->r[5], copies, size, 0) &&
		   (!bytes || aot_stack(s, s->r[4] - pushes * size - bytes + 1, 1, 1, 1));
}

u32 aot_interrupt(AotState *s, u32 vector)
{
	const CPUI386 *cpu = aot_cpu;
	const u32 flags = aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400) | s->eflags;
	const u32 push[] = { flags, s->sel[1], s->eip }, sp = s->r[4];
	if ((cpu->flags & VM) || cpu->idt.base) return AOT_REFUSED(REFUSED_INT);
	const u64 to = aot_read(s, vector * 4, 4);
	if (to >> 32) return AOT_REFUSED(REFUSED_INT);
	if (!aot_stack(s, sp, 3, 2, 1)) return AOT_REFUSED(REFUSED_INT);
	for (u32 i = 0; i < 3; i++)
		if (aot_write(s, s->base[2] + ((sp - 2 - 2 * i) & 0xffff), 2, push[i] & 0xffff)) return AOT_REFUSED(REFUSED_INT);
	aot_low(&s->r[4], sp - 6);
	s->eflags &= ~0x300u;
	s->sel[1] = (u32)to >> 16;
	s->base[1] = s->sel[1] << 4;
	s->eip = (u32)to & 0xffff;
	return AOT_LEAVE;
}

static bool aot_system_run(CPUI386 *cpu, u32 op, u32 a, u32 b)
{
	const bool narrow = !(op & AOT_SYSTEM_WIDE);
	switch (op & ~AOT_SYSTEM_WIDE) {
	case AOT_SYSTEM_CALL: return pmcall(cpu, narrow, a, b, false);
	case AOT_SYSTEM_JUMP: return pmcall(cpu, narrow, a, b, true);
	case AOT_SYSTEM_RETURN: return pmret(cpu, narrow, a, false);
	case AOT_SYSTEM_IRET: return pmret(cpu, narrow, 0, true);
	case AOT_SYSTEM_INT: {
		bool committed = false;
		cpu->ip = cpu->next_ip;
		return call_isr(cpu, a, false, 0, &committed); }
	case AOT_SYSTEM_STI:
		if (get_IOPL(cpu) < cpu->cpl || cpu->intr) return false;
		cpu->flags |= IF;
		return true;
	case AOT_SYSTEM_POPF: {
		OptAddr from;
		const u32 sp = REGi(4), size = narrow ? 2 : 4;
		const u32 kept = VM | (cpu->cpl > 0 ? IOPL : 0) | (get_IOPL(cpu) < cpu->cpl ? IF : 0) | (narrow ? 0xffff0000u : 0);
		if (!translate(cpu, &from, 1, SEG_SS, sp & cpu->sp_mask, size, cpu->cpl)) return false;
		const u32 flags = narrow ? load16(cpu, &from) : load32(cpu, &from);
		if (flags & TF) return false;
		cpu->flags = (((cpu->flags & kept) | (flags & ~kept)) & cpu->flags_mask) | 2;
		REGi(4) = (sp & ~cpu->sp_mask) | ((sp + size) & cpu->sp_mask);
		return true; }
	}
	return false;
}

static void aot_segment_out(AotState *s, const CPUI386 *cpu, u32 i)
{
	const struct I386Segment *from = &cpu->seg[i];
	s->sel[i] = from->sel;
	s->base[i] = from->base;
	for (u32 k = 0; k < 6; k++) s->ok[i][k / 3][k % 3] = from->ok[k / 3][k % 3];
}

static bool aot_segment_fits(const CPUI386 *cpu, const struct I386Segment *to, u32 i, bool any)
{
	if (i == SEG_SS && !(to->flags & SEG_B_BIT) != cpu->code16) return false;
	return any || cpu->code16 || i > SEG_DS || (!to->base && to->ok[0][2] == 0xfffffffdu && to->ok[1][2] == 0xfffffffdu);
}

enum { VGA_PORTS = 0x3c0, VGA_PORT_CHECKS = 16, AOT_REAL_END = 0x110000 };
static struct { u32 open, pair, checked, writes; unsigned changes; const GuestClock *clock; struct VGAState *vga; } aot_vga;

extern uint32_t i8257_memory_writes;

static void aot_vga_lend(void);

static void aot_vga_forget(void)
{
	aot_vga.open = aot_vga.pair = aot_vga.checked = 0;
	aot_vga_lend();
}

enum { AOT_ACCEPTED = 32, AOT_AS_DATA = 0, AOT_AS_STACK, AOT_AS_CODE };
typedef struct {
	u32 key, low, high, top;
	struct I386Segment seg;
} AotAccepted;
static AotAccepted aot_accepted[AOT_ACCEPTED];

static const u8 *aot_readable(CPUI386 *cpu, u32 lin, u32 size)
{
	u32 at = lin;
	if ((lin & 4095) > 4096 - size) return NULL;
	if (cpu->cr0 & CR0_PG) {
		const struct tlb_entry *ent = &cpu->tlb.tab[(lin >> 12) % tlb_size];
		if (ent->lpgno != lin >> 12 || ent->pte_lookup[0][0]) return NULL;
		at = ent->xaddr ^ lin;
	}
	if (at >= (u32)cpu->phys_mem_size || !direct_page(cpu, at)) return NULL;
	return cpu->phys_mem + at;
}

static const u8 *aot_descriptor(CPUI386 *cpu, u32 sel)
{
	const struct I386Segment *local = &cpu->seg[SEG_LDT];
	const u32 base = sel & 4 ? local->base : cpu->gdt.base, limit = sel & 4 ? local->limit : cpu->gdt.limit;
	if (!(cpu->cr0 & 1) || cpu->flags & VM || !(sel & ~3u) || (sel | 7) > limit) return NULL;
	return aot_readable(cpu, base + (sel & ~7u), 8);
}

static u32 aot_accepted_key(const CPUI386 *cpu, u32 as, u32 sel) { return sel | (u32)cpu->cpl << 16 | as << 18 | 1u << 20; }
static AotAccepted *aot_accepted_at(u32 as, u32 sel) { return &aot_accepted[((sel >> 3) + as * 11) % AOT_ACCEPTED]; }

static const struct I386Segment *aot_accepted_before(CPUI386 *cpu, u32 as, u32 sel)
{
	const AotAccepted *was = aot_accepted_at(as, sel);
	if (was->key != aot_accepted_key(cpu, as, sel) || was->top != cpu->direct_top) return NULL;
	const u8 *now = aot_descriptor(cpu, sel);
	return now && AOT_M32(now) == was->low && AOT_M32(now + 4) == was->high ? &was->seg : NULL;
}

static void aot_accept(CPUI386 *cpu, u32 as, u32 i)
{
	const u32 sel = cpu->seg[i].sel;
	const u8 *now = aot_descriptor(cpu, sel);
	if (now) *aot_accepted_at(as, sel) = (AotAccepted){aot_accepted_key(cpu, as, sel), AOT_M32(now), AOT_M32(now + 4), cpu->direct_top, cpu->seg[i]};
}

static void aot_segment_take(AotState *s, CPUI386 *cpu, u32 i, const struct I386Segment *from)
{
	cpu->seg[i] = *from;
	cpu->seg[i].host = cpu->phys_mem + from->base;
	seg_changes++;
	aot_segment_out(s, cpu, i);
}

static void aot_flags_in(AotState *s, u32 flags)
{
	s->cc_op = OP_EFLAGS;
	s->cc_src = flags & FLAGS_;
	s->cc_dst = s->cc_src2 = 0;
	s->eflags = flags & ~(FLAGS_ | 0x400);
	s->df = flags & 0x400 ? -1 : 1;
}

static bool aot_return_alike(AotState *s, CPUI386 *cpu, u32 op, u32 drop)
{
	const bool iret = (op & ~AOT_SYSTEM_WIDE) == AOT_SYSTEM_IRET;
	const u32 size = op & AOT_SYSTEM_WIDE ? 4 : 2, all = iret ? 3 * size : 2 * size, mask = cpu->sp_mask;
	const u32 sp = s->r[4], at = sp & mask, last = at + all - size;
	const struct I386Segment *stack = &cpu->seg[SEG_SS], *code;
	if (last < at || last > mask || last >= stack->ok[0][size >> 1] || (iret && (cpu->cpl || s->eflags & NT))) return false;
	const u8 *from = aot_readable(cpu, stack->base + at, all);
	if (!from) return false;
	const u32 ip = size == 4 ? AOT_M32(from) : AOT_M16(from), sel = AOT_M16(from + size);
	if (!(code = aot_accepted_before(cpu, AOT_AS_CODE, sel))) return false;
	if (iret) {
		const u32 flags = size == 4 ? AOT_M32(from + 8) : (s->eflags & 0xffff0000) | AOT_M16(from + 4);
		if (flags & (VM | TF)) return false;
		cpu->flags = (flags & EFLAGS_MASK) | 2;
		cpu->cc.mask = 0;
		aot_flags_in(s, cpu->flags);
		aot_vga_forget();
	}
	aot_segment_take(s, cpu, SEG_CS, code);
	cpu->code16 = !(code->flags & SEG_D_BIT);
	s->r[4] = (sp & ~mask) | ((sp + all + drop) & mask);
	s->eip = ip;
	return true;
}

static noinline u32 aot_system_whole(AotState *s, u32 op, u32 a, u32 b)
{
	CPUI386 *cpu = aot_cpu;
	const uword cr2 = cpu->cr2, err = cpu->excerr, mask = cpu->sp_mask;
	const int no = cpu->excno;
	if (op == AOT_SYSTEM_ROOM) return aot_room(s, a, b) ? AOT_CONTINUE : AOT_INTERP;
	if ((op & ~AOT_SYSTEM_ANY) < 6) {
		const bool any = op & AOT_SYSTEM_ANY;
		op &= 7;
		const struct I386Segment was = cpu->seg[op];
		if (load_seg(cpu, op, a, true) && aot_segment_fits(cpu, &cpu->seg[op], op, any)) {
			aot_accept(cpu, op == SEG_SS ? AOT_AS_STACK : AOT_AS_DATA, op);
			aot_segment_out(s, cpu, op);
			return AOT_CONTINUE;
		}
		cpu->seg[op] = was;
		cpu->sp_mask = mask;
		goto refused;
	}
	if (op == AOT_SYSTEM_STI && s->steps <= 0) return AOT_REFUSED(REFUSED_FLAGS);
	if (ne_check && op == AOT_SYSTEM_INT) return AOT_REFUSED(REFUSED_INT);
	if (ne_check && (op & ~AOT_SYSTEM_WIDE) == AOT_SYSTEM_CALL)
		for (u32 i = 1, size = op & AOT_SYSTEM_WIDE ? 4 : 2; i < 3; i++) ne_note(s, s->base[SEG_SS] + ((s->r[4] - i * size) & mask), size);
	struct I386Segment was[6];
	const int cpl = cpu->cpl;
	const bool code16 = cpu->code16;
	const uword flags = cpu->flags;
	const u32 what = op & ~AOT_SYSTEM_WIDE;
	const bool moves = what < AOT_SYSTEM_POPF, returns = what == AOT_SYSTEM_RETURN || (what == AOT_SYSTEM_IRET && !(s->eflags & NT));
	if (moves) memcpy(was, cpu->seg, sizeof was);
	for (int i = 0; i < 8; i++) REGi(i) = s->r[i];
	cpu->flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400);
	cpu->cc.mask = 0;
	cpu->next_ip = s->eip;
	if (!aot_system_run(cpu, op, a, b)) {
		if (moves) memcpy(cpu->seg, was, sizeof was);
		cpu->cpl = cpl;
		cpu->code16 = code16;
		cpu->sp_mask = mask;
		cpu->flags = flags;
		goto refused;
	}
	for (int i = 0; i < 8; i++) s->r[i] = REGi(i);
	refresh_flags(cpu);
	cpu->cc.mask = 0;
	aot_flags_in(s, cpu->flags);
	aot_vga_forget();
	if (!moves) return (op & ~AOT_SYSTEM_WIDE) == AOT_SYSTEM_POPF && aot_waiting(s) ? AOT_LEAVE : AOT_CONTINUE;
	s->eip = cpu->next_ip;
	for (u32 i = 0; i < 6; i++) aot_segment_out(s, cpu, i);
	ftlb_check(cpu);
	if (returns && cpl == cpu->cpl) aot_accept(cpu, AOT_AS_CODE, SEG_CS);
	return AOT_LEAVE;
refused:
	cpu->cr2 = cr2;
	cpu->excerr = err;
	cpu->excno = no;
	const u32 kind = op & ~(AOT_SYSTEM_WIDE | AOT_SYSTEM_ANY);
	return kind < 6 ? AOT_REFUSED(REFUSED_SEGMENT) : kind <= AOT_SYSTEM_IRET ? AOT_REFUSED(REFUSED_FAR) : kind == AOT_SYSTEM_INT ? AOT_REFUSED(REFUSED_INT) : AOT_REFUSED(REFUSED_FLAGS);
}

u32 aot_system(AotState *s, u32 op, u32 a, u32 b)
{
	CPUI386 *cpu = aot_cpu;
	const u32 i = op & ~AOT_SYSTEM_ANY, what = op & ~AOT_SYSTEM_WIDE;
	if (i < 6) {
		const struct I386Segment *to = aot_accepted_before(cpu, i == SEG_SS ? AOT_AS_STACK : AOT_AS_DATA, a & 0xffff);
		if (to && aot_segment_fits(cpu, to, i, op & AOT_SYSTEM_ANY)) {
			aot_segment_take(s, cpu, i, to);
			return AOT_CONTINUE;
		}
	} else if ((what == AOT_SYSTEM_RETURN || what == AOT_SYSTEM_IRET) && aot_return_alike(s, cpu, op, what == AOT_SYSTEM_RETURN ? a : 0)) return AOT_LEAVE;
	return aot_system_whole(s, op, a, b);
}

static bool aot_dma(void)
{
#ifdef AOT_KEEP_CHECK
	static u32 writes;
	extern uint32_t i8257_memory_writes;
	if (writes == i8257_memory_writes) return false;
	writes = i8257_memory_writes;
	aot_vga_forget();
	aot_code_check_epoch++;
	return true;
#else
	return false;
#endif
}

static const u8 *aot_task_word(CPUI386 *cpu, u32 lin)
{
	const u32 page = lin >> 12;
	const struct ftlb_entry *e = &ftlb_both[0][page & (FTLB_N - 1)];
	if ((lin & 0xfff) == 0xfff) return NULL;
	if (unlikely(e->rtag != page)) {
		struct ftlb_entry *const was = ftlb;
		const int cpl = cpu->cpl;
		ftlb = ftlb_both[0];
		cpu->cpl = 0;
		const u8 *p = aot_fast_page(cpu, lin, 2, 0);
		cpu->cpl = cpl;
		ftlb = was;
		aot_refused = false;
		return p;
	}
	return (const u8 *)(uintptr_t)(lin + e->delta);
}

static bool aot_port_open(CPUI386 *cpu, u32 port, u32 size)
{
	const struct I386Segment *task = &cpu->seg[SEG_TR];
	if (task->limit < 103) return false;
	const u8 *p = aot_task_word(cpu, task->base + 102);
	if (!p) return false;
	const u32 at = AOT_M16(p) + port / 8;
	if (at >= task->limit || !(p = aot_task_word(cpu, task->base + at))) return false;
	return !(AOT_M16(p) >> (port & 7) & ((1 << size) - 1));
}

static bool aot_out_of_reach(const CPUI386 *cpu, const u32 *page, u32 n)
{
	if (!(cpu->flags & VM)) return false;
	u32 lo = page[0], hi = page[0];
	for (u32 i = 1; i < n; i++) {
		if (page[i] < lo) lo = page[i];
		if (page[i] > hi) hi = page[i];
	}
	if (!(cpu->cr0 & 0x80000000u)) return lo >= AOT_REAL_END >> 12;
	const u32 *const table = (const u32 *)bart_phys(cpu, page[n - 1] << 12), from = lo << 12, bytes = (hi - lo + 1) << 12;
#pragma GCC unroll 8
	for (u32 i = 0; i < AOT_REAL_END >> 12; i++) {
		if (likely(table[i] - from >= bytes) || (table[i] & 7) != 7) continue;
		for (u32 k = 0; k < n; k++) if (page[k] == table[i] >> 12) return false;
	}
	return true;
}

static bool aot_io_is_unrestricted(const CPUI386 *cpu) { return !(cpu->cr0 & 1) || (!(cpu->flags & VM) && cpu->cpl <= get_IOPL(cpu)); }

static u32 aot_vga_ports(CPUI386 *cpu)
{
#if defined(AOT_VERIFY) && !(defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS))
	return 0;
#endif
	if (aot_io_is_unrestricted(cpu)) return 0xffffffff;
	const struct I386Segment *task = &cpu->seg[SEG_TR];
	const u8 *const base = task->limit < 103 ? NULL : aot_task_word(cpu, task->base + 102);
	if (!base) return 0;
	const u32 at = AOT_M16(base) + VGA_PORTS / 8;
	const u8 *const low = at + 3 < task->limit ? aot_task_word(cpu, task->base + at) : NULL;
	const u8 *const high = low ? aot_task_word(cpu, task->base + at + 2) : NULL;
	if (!high) return 0;
	u32 page[] = { bart_page_guest_of((base - cpu->phys_mem) >> 12), bart_page_guest_of((low - cpu->phys_mem) >> 12), bart_page_guest_of((high - cpu->phys_mem) >> 12), 0, 0 }, n = 3;
	if (cpu->cr0 & 0x80000000u) {
		const u32 directory = cpu->cr3 & ~4095u;
		if (directory >= (u32)cpu->phys_mem_size) return 0;
		const u32 table = AOT_M32(bart_phys(cpu, directory));
		if ((table & 0x81) != 1 || table >= (u32)cpu->phys_mem_size) return 0;
		page[n++] = directory >> 12;
		page[n++] = table >> 12;
	}
	return aot_out_of_reach(cpu, page, n) ? ~(AOT_M16(low) | (u32)AOT_M16(high) << 16) : 0;
}

static noinline void aot_vga_count(CPUI386 *cpu)
{
	if (!aot_vga.checked) {
		aot_vga.checked = 1;
		aot_vga.changes = seg_changes;
		aot_vga.writes = i8257_memory_writes;
		aot_vga.vga = pc_vga(cpu->cb.io, &aot_vga.clock);
	}
	if (aot_vga.checked == VGA_PORT_CHECKS - 1 || (aot_vga.checked == 1 && aot_io_is_unrestricted(cpu))) {
		aot_vga.checked = VGA_PORT_CHECKS;
		aot_vga.open = aot_vga_ports(cpu);
		aot_vga.pair = aot_vga.open & aot_vga.open >> 1;
		aot_vga_lend();
	}
}

static inline bool aot_vga_counted(CPUI386 *cpu, u32 port)
{
	if (port - VGA_PORTS >= 32) return false;
	if (likely(aot_vga.checked - 1 < VGA_PORT_CHECKS - 2)) aot_vga.checked++;
	else aot_vga_count(cpu);
#if defined(AOT_VERIFY) && !(defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS))
	return false;
#endif
	return true;
}

static inline bool aot_vga_quiet(void) { return (u32)aot_cpu->cycle - aot_vga.clock->start < aot_vga.clock->limit; }

static inline bool aot_vga_ready(const AotState *s, u32 port, u32 open)
{
	if (!open || port - VGA_PORTS >= 32 || !(open >> (port - VGA_PORTS) & 1)) return false;
	aot_cpu->cycle = aot_deadline - s->steps;
	return aot_vga_quiet();
}

static bool aot_port(AotState *s, u32 port, u32 size)
{
	CPUI386 *cpu = aot_cpu;
#if defined(AOT_VERIFY) && !(defined(AOT_VERIFY_EXACT) && defined(NATIVE_PROGRAMS))
	return false;
#endif
	if (!aot_io_is_unrestricted(cpu) && !aot_port_open(cpu, port, size) && !fast_port(cpu, port, size * 8)) return AOT_REFUSED(REFUSED_PORT), false;
	cpu->cycle = aot_deadline - s->steps;
	return true;
}

static u32 aot_port_done(AotState *s)
{
	if (unlikely(tlb_gen != ftlb_gen)) ftlb_flush(aot_cpu);
	return aot_dma() || aot_waiting(s) ? AOT_LEAVE : AOT_CONTINUE;
}

static u32 aot_port_cell(CPUI386 *cpu, u32 port, u32 size)
{
	return size == 1 ? cpu->cb.io_read8(cpu->cb.io, port) : size == 2 ? cpu->cb.io_read16(cpu->cb.io, port) : cpu->cb.io_read32(cpu->cb.io, port);
}

static void aot_port_put(CPUI386 *cpu, u32 port, u32 size, u32 v)
{
	if (size == 1) cpu->cb.io_write8(cpu->cb.io, port, v);
	else if (size == 2) cpu->cb.io_write16(cpu->cb.io, port, v);
	else cpu->cb.io_write32(cpu->cb.io, port, v);
}

static noinline u64 aot_port_in(AotState *s, u32 port, u32 size)
{
	CPUI386 *cpu = aot_cpu;
	const bool vga = aot_vga_counted(cpu, port);
	if (!aot_port(s, port, size)) return AOT_RESULT(0, AOT_INTERP);
	if (vga && size == 1 && aot_vga_quiet()) return AOT_RESULT(vga_ioport_read(aot_vga.vga, port) & 0xff, AOT_CONTINUE);
	const u32 v = aot_port_cell(cpu, port, size);
	return AOT_RESULT(v, aot_port_done(s));
}

u64 aot_port_read(AotState *s, u32 port, u32 size)
{
	if (size == 1 && aot_vga_ready(s, port, aot_vga.open)) return AOT_RESULT(vga_ioport_read(aot_vga.vga, port) & 0xff, AOT_CONTINUE);
	return aot_port_in(s, port, size);
}

static noinline u32 aot_port_out(AotState *s, u32 port, u32 value, u32 size)
{
	CPUI386 *cpu = aot_cpu;
	const bool vga = aot_vga_counted(cpu, port);
	if (!aot_port(s, port, size)) return AOT_INTERP;
	if (vga && size == 1 && aot_vga_quiet()) {
		vga_ioport_write(aot_vga.vga, port, value & 0xff);
		return AOT_CONTINUE;
	}
	aot_port_put(cpu, port, size, value);
	return aot_port_done(s);
}

static noinline u32 aot_vga_pair(u32 port, u32 value)
{
	vga_ioport_write(aot_vga.vga, port, value & 0xff);
	vga_ioport_write(aot_vga.vga, port + 1, value >> 8 & 0xff);
	return AOT_CONTINUE;
}

u32 aot_port_write(AotState *s, u32 port, u32 value, u32 size)
{
	if (size == 2 && aot_vga_ready(s, port, aot_vga.pair)) return aot_vga_pair(port, value);
	if (size == 1 && aot_vga_ready(s, port, aot_vga.open)) {
		vga_ioport_write(aot_vga.vga, port, value & 0xff);
		return AOT_CONTINUE;
	}
	return aot_port_out(s, port, value, size);
}

static u32 aot_repeat_port(AotState *s, u32 op)
{
	CPUI386 *cpu = aot_cpu;
	const bool in = (op & 0xff) == 0x6c;
	const u32 size = op >> 8 & 15, segment = in ? 0 : op >> 12 & 15, mask = op & AOT_REPEAT_WIDE ? ~0u : 0xffff, port = s->r[2] & 0xffff;
	u32 left = s->r[1] & mask, used = 0, *const index = &s->r[in ? 7 : 6];
	const u32 each = in ? INS_STEPS : OUTS_STEPS, lead = aot_string_lead(), most = aot_string_rounds(each, 0, left, s->steps - (s32)lead);
	const long start = aot_deadline - s->steps + lead;
	if (ne_check || !aot_port(s, port, size)) return AOT_INTERP;
	cpu->cycle = start;
	while (used < most) {
		const u32 off = *index & mask, lin = s->base[segment] + off;
		u32 n = aot_string_span(s, segment, in, off, size, mask);
		if (!n) break;
		if (n > most - used) n = most - used;
		const u32 back = s->df < 0 ? (n - 1) * size : 0;
		if (in && aot_patches(cpu, lin - back, (lin & 4095) + size > 4096 ? 4096 - (lin & 4095) : n * size)) break;
		u8 *const p = s->df > 0 && !(lin & (size - 1)) ? aot_fast_page(cpu, lin, n * size, in) : NULL;
		const uintptr_t at = (uintptr_t)p - (uintptr_t)cpu->phys_mem;
		int done = 0;
		aot_refused = false;
		if (p && at < (uintptr_t)cpu->phys_mem_size) {
			if (in && cpu->cb.io_read_string) done = cpu->cb.io_read_string(cpu->cb.io, port, p, size, n);
			if (!in && cpu->cb.io_write_string) done = cpu->cb.io_write_string(cpu->cb.io, port, p, size, n);
			if (in && done > 0) bart_note_write(at, done * size);
		}
		if (done <= 0) {
			done = 1;
			if (!aot_string_reach(cpu, lin, size, in)) break;
			const u32 v = in ? 0 : aot_string_load(cpu, lin, size);
			cpu->cycle = start + (used + 1) * each;
			if (in) aot_string_store(cpu, lin, size, aot_port_cell(cpu, port, size));
			else aot_port_put(cpu, port, size, v);
		}
		*index = (*index & ~mask) | ((off + done * s->df * size) & mask);
		left -= done;
		s->r[1] = (s->r[1] & ~mask) | left;
		used += done;
		cpu->cycle = start + used * each;
		if (left && aot_waiting(s)) break;
	}
	aot_refused = false;
	if (left && !used) {
		cpu->cycle = aot_deadline - s->steps;
		return AOT_REFUSED(REFUSED_STRING);
	}
	aot_string_done(s, lead + used * each, !left);
	if (aot_port_done(s) == AOT_LEAVE && s->steps > 0) {
		aot_deadline -= s->steps;
		s->steps = 0;
	}
	return left ? AOT_REFUSED(REFUSED_STRING) : AOT_CONTINUE;
}

static struct { const CPUI386 *cpu; unsigned changes; bool lent; } aot_segments;

static inline void aot_take_segment(CPUI386 *cpu, int i)
{
	const struct I386Segment *const from = &cpu->seg[i];
	AotState *s = &aot_s;
	s->sel[i] = from->sel;
	s->base[i] = from->base;
	s->ok[i][0][0] = from->ok[0][0];
	s->ok[i][0][1] = from->ok[0][1];
	s->ok[i][0][2] = from->ok[0][2];
	s->ok[i][1][0] = from->ok[1][0];
	s->ok[i][1][1] = from->ok[1][1];
	s->ok[i][1][2] = from->ok[1][2];
}

static void aot_take(CPUI386 *cpu, s32 steps)
{
	aot_deadline = (unsigned long)cpu->cycle + steps;
	AotState *s = &aot_s;
	if (cpu->cc.mask) refresh_flags(cpu);
	cpu->cc.mask = 0;
#pragma GCC unroll 8
	for (int i = 0; i < 8; i++)
#ifdef I386_OPT1
		s->r[i] = cpu->gprx[i].r32;
#else
		s->r[i] = cpu->gpr[i];
#endif
	if (aot_segments.lent || aot_segments.changes != seg_changes || aot_segments.cpu != cpu)
		for (int i = 0; i < 6; i++) aot_take_segment(cpu, i);
	aot_segments.cpu = cpu;
	aot_segments.changes = seg_changes;
	aot_segments.lent = true;
	s->eip = cpu->next_ip;
	s->cc_op = OP_EFLAGS;
	s->cc_src = cpu->flags & FLAGS_;
	s->cc_dst = s->cc_src2 = 0;
	s->eflags = cpu->flags & ~(FLAGS_ | 0x400);
	s->df = cpu->flags & 0x400 ? -1 : 1;
	s->mem = cpu->phys_mem;
	aot_cpu = cpu;
	if (aot_vga.checked && (aot_vga.changes != seg_changes || aot_vga.writes != i8257_memory_writes)) aot_vga_forget();
	s->steps = steps;
	s->ram_end = AOT_DIRECT_END - 3;
}

static void aot_export(CPUI386 *cpu)
{
	AotState *s = &aot_s;
	const bool held = aot_segments.lent && aot_segments.changes == seg_changes && aot_segments.cpu == cpu;
	const bool keep = aot_vga.checked && (cpu->flags & VM) && aot_vga.changes == seg_changes;
#pragma GCC unroll 8
	for (int i = 0; i < 8; i++)
#ifdef I386_OPT1
		cpu->gprx[i].r32 = s->r[i];
#else
		cpu->gpr[i] = s->r[i];
#endif
#pragma GCC unroll 6
	for (int i = 0; i < 6; i++)
		if (unlikely(cpu->seg[i].sel != s->sel[i])) {
			set_seg(cpu, i, s->sel[i]);
			aot_take_segment(cpu, i);
		}
	aot_segments.changes = seg_changes;
	aot_segments.lent = !held;
	if (keep) aot_vga.changes = seg_changes;
	cpu->flags = s->eflags | aot_cc_all(s->cc_dst, s->cc_src, s->cc_src2, s->cc_op) | (s->df & 0x400);
	cpu->cc.mask = 0;
	cpu->next_ip = s->eip;
}

#include "hma.h"
#include "ne-guard.h"
#include "le-guard.h"
static inline bool aot_mode_allows_native(CPUI386 *cpu)
{
	if (!(cpu->cr0 & 1)) return !(cpu->cr0 & 0x80000000u) && !(cpu->flags & VM) && cpu->code16;
	return (cpu->flags & VM) && (cpu->flags & 0x3000) == 0x3000 && (!(cpu->cr0 & 0x80000000u) || aot_map_ok(cpu));
}

#define aot_interpret fast_exec
#ifdef AOT_VERIFY
#include "aot_verify.h"
#endif
#include "dos-bartfile.h"

static void bart_scan(void)
{
	memset(&aot_s, 0, sizeof aot_s);
	aot_code_check_epoch++;
	aot_map = AOT_MAP_UNCHECKED;
	bart.live.mark = 0;
	bart.live.stop_open = 0;
	program_scan();
}

#ifdef BUILD_ESP32
#include "riscv/csr.h"
static unsigned long long bart_core_cycles(void)
{
	u32 high, low;
	do {
		high = RV_READ_CSR(mcycleh);
		low = RV_READ_CSR(mcycle);
	} while (high != RV_READ_CSR(mcycleh));
	return (unsigned long long)high << 32 | low;
}

static unsigned long long bart_core_retired(void)
{
	u32 high, low;
	do {
		high = RV_READ_CSR(minstreth);
		low = RV_READ_CSR(minstret);
	} while (high != RV_READ_CSR(minstreth));
	return (unsigned long long)high << 32 | low;
}
#else
static unsigned long long bart_core_cycles(void) { return 0; }
static unsigned long long bart_core_retired(void) { return 0; }
#endif

static void bart_publish_name(char *name, const char *path)
{
	const char *from = strrchr(path, '/');
	from = from ? from + 1 : path;
	size_t n = strlen(from);
	if (n > 5 && !strcasecmp(from + n - 5, ".bart")) n -= 5;
	if (n > BART_NAME - 1) n = BART_NAME - 1;
	memset(name, 0, BART_NAME);
	for (size_t i = 0; i < n; i++) name[i] = from[i] < 0x20 || from[i] > 0x7e || from[i] == '"' || from[i] == '\\' ? '_' : from[i];
}

static void bart_publish_programs(BartCopy *c, bool clear)
{
	const DosProgram *top[BART_PROGRAMS];
	u8 place[BART_NO_OWNER + 1];
	u32 n = 0;
	memset(place, BART_NO_OWNER, sizeof place);
	c->found = c->loaded = c->arena_used = 0;
	c->arena_size = program_limit() - ARENA_FROM;
	for (const ProgramSlot *s = program_slot; s < program_slot + PROGRAM_SLOTS; s++) if (program_holds(s)) c->arena_used += s->file.rooms + s->file.banks;
	for (DosProgram *p = programs; p; p = p->next) {
		if (clear) p->since = p->retired;
		const unsigned long long run = p->retired - p->since;
		c->found++;
		c->loaded += p->slot != NULL;
		u32 i = n;
		while (i && (top[i - 1]->retired - top[i - 1]->since < run || (top[i - 1]->retired - top[i - 1]->since == run && !top[i - 1]->slot && p->slot))) i--;
		if (i == BART_PROGRAMS) continue;
		if (n < BART_PROGRAMS) n++;
		for (u32 k = n - 1; k > i; k--) top[k] = top[k - 1];
		top[i] = p;
	}
	c->programs = n;
	for (u32 i = 0; i < n; i++) {
		BartProgram *const to = &c->program[i];
		bart_publish_name(to->name, top[i]->path);
		to->instructions = top[i]->retired - top[i]->since;
		to->functions = top[i]->nfunction;
		to->code = top[i]->code;
		to->crc = top[i]->head.crc;
		to->program_crc = top[i]->head.program;
		to->loaded = top[i]->slot != NULL;
		place[top[i]->index] = top[i]->index == BART_NO_OWNER ? BART_NO_OWNER : (u8)i;
	}
	c->sites = bart_sites_top(bart.live.site, c->site, BART_TOP);
	for (u32 i = 0; i < c->sites; i++) c->site[i].owner = place[c->site[i].owner];
}

static void bart_publish(CPUI386 *cpu, int64_t now, unsigned wanted)
{
	BartLive *const l = &bart.live;
	const BartSeen seen = { bart_calls, bart_single, bart_outside, bart_changed, bart_flips, bart_checks, l->native, l->interpreted,
		aot_smc_exits, aot_map_checks, aot_map_bad, bart_core_cycles(), bart_core_retired() }, was = bart.seen;
	BartCopy *const c = bart_publish_begin(&bart.out);
	const bool clear = wanted != c->clears;
	bart_exit_work(l, (u32)cpu->cycle, l->native + program_native);
	if (clear) {
		memset(c, 0, offsetof(BartCopy, clears));
		memset(l->site, 0, sizeof l->site);
		c->clears = wanted;
		c->depth = 0;
		c->since_ms = (uint64_t)now / 1000;
	} else {
		c->translated += (u32)(seen.native - was.native);
		c->interpreted += (u32)(seen.interpreted - was.interpreted);
		c->entries += (u32)(seen.calls - was.calls);
		c->inside += (u32)(seen.single - was.single);
		c->outside += (u32)(seen.outside - was.outside);
		c->changed += (u32)(seen.changed - was.changed);
		c->page_flips += (u32)(seen.flips - was.flips);
		c->checks += (u32)(seen.checks - was.checks);
		c->overwritten += seen.smc - was.smc;
		c->maps += seen.maps - was.maps;
		c->maps_refused += seen.maps_bad - was.maps_bad;
		c->cycles += seen.cycles - was.cycles;
		c->retired += seen.retired - was.retired;
		c->deadlines += l->deadlines;
		c->waits += l->waits;
		c->lookups += l->lookups;
		c->video += l->video;
		c->linear_clears += l->linear_clears;
		c->unloads += l->unloads;
		c->read_bytes += l->read_bytes;
		c->load_us += l->load_us;
		for (int i = 0; i < BART_EXIT_KINDS; i++) {
			c->reason[i] += l->reason[i];
			c->work[i] += l->work[i];
			c->exits += l->reason[i];
		}
		for (int i = 0; i < BART_IRQS; i++) c->irq[i] += l->irq[i];
		if (l->depth > c->depth) c->depth = l->depth;
	}
	memset(l->reason, 0, sizeof l->reason);
	memset(l->work, 0, sizeof l->work);
	memset(l->irq, 0, sizeof l->irq);
	l->deadlines = l->waits = l->lookups = l->video = l->linear_clears = l->unloads = l->read_bytes = l->load_us = l->depth = 0;
	bart.seen = seen;
	c->uptime_ms = (uint64_t)now / 1000;
	c->paging = !!(cpu->cr0 & 0x80000000u);
	c->ram_window = program_open_ram.bytes;
	c->store_window = program_word[BARTFILE_STORE_TO / 4] > aot_s.store_from ? program_word[BARTFILE_STORE_TO / 4] - aot_s.store_from : 0;
	c->refused = l->refused;
	bart_publish_programs(c, clear);
	bart_publish_end(&bart.out);
}

static noinline void bart_report(CPUI386 *cpu, unsigned wanted)
{
	const int64_t now = bart_us();
	if (wanted == bart.out.copy.clears && now - bart.at < BART_PUBLISH_US) return;
	bart.at = now;
	bart_publish(cpu, now, wanted);
}

static int aot_exec(CPUI386 *cpu, int stepcount)
{
	PROF_IN();
#ifdef AOT_PROFILE
	prof_print_and_reset_when_due();
#endif
	if (atomic_load_explicit(&bart_pending, memory_order_relaxed) && atomic_exchange(&bart_pending, false)) bart_scan();
	program_check(cpu);
	static unsigned tick;
	const unsigned wanted = atomic_load_explicit(&bart.wanted, memory_order_relaxed);
	if (!(tick++ & 63) || unlikely(wanted != bart.out.copy.clears)) bart_report(cpu, wanted);
	const unsigned long deadline = cpu->cycle + stepcount;
	const u32 began = (u32)cpu->cycle, at = cpu->seg[SEG_CS].base + cpu->next_ip;
	int r;
	do {
		if (program_active || program_owns(cpu)) r = program_exec(cpu, stepcount);
		else {
			if (unlikely(bart.live.stop_open)) program_left_outside(cpu, program_resumed(cpu));
			r = fast_exec(cpu, stepcount);
		}
		if (!r || !program_owns(cpu)) break;
		stepcount = (int)(deadline - cpu->cycle);
	} while (stepcount > 0 && !cpu->stop && !fast_rescheduled && !(cpu->intr && (cpu->flags & IF)));
	program_sample(cpu, at, (u32)cpu->cycle - began);
	PROF_OUT(6);
	return r;
}
