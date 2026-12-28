#ifndef AOT_GEN_H
#define AOT_GEN_H
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef struct AotState {
	u32 r[8], eip, cc_dst, cc_src, cc_src2, cc_op, base[6], sel[6], eflags, ignored, next;
	s32 steps, df;
	u32 rs;
	const bool *irq;
	bool idt0;
	u32 flags_mask;
	u8 *mem;
	void *cpu;
	u32 vm, fault, done, code_lo, code_n, extra;
	u32 ok[6][2][3];
} AotState;
int aot_code_store(AotState *, u32, u32);
int aot_invalidate_if_range_hits_code(AotState *, u32, u32);
typedef u32 AotFn(AotState *, u32);
typedef struct { u32 key; u16 fn, label; } AotEntry;
typedef struct { u32 lo, hi : 21, more : 11; } AotRange;
#include "aot_cfg.h"
extern const AotEntry aot_hash[];
extern AotFn *const aot_fn[];
extern const AotRange aot_range[];
extern const u16 aot_segs[];
extern const u32 aot_reloc[];
extern const u8 aot_image[];
enum AotExit { AOT_LEAVE, AOT_CHAIN, AOT_INTERP, AOT_STOP, AOT_FAULT, AOT_KERNEL_INT = 0x494e5400 };
u32 aot_load_for_update8(AotState *, u32), aot_load_for_update16(AotState *, u32), aot_load_for_update32(AotState *, u32);
#ifndef likely
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#endif

u32 aot_ld8(AotState *, u32), aot_ld16(AotState *, u32), aot_ld32(AotState *, u32);
void aot_st8(AotState *, u32, u32), aot_st16(AotState *, u32, u32), aot_st32(AotState *, u32, u32);
u32 aot_cc_all(u32, u32, u32, u32), aot_cc_c(u32, u32, u32, u32);

typedef struct __attribute__((packed)) { u16 v; } AotU16;
typedef struct __attribute__((packed)) { u32 v; } AotU32;
typedef u16 __attribute__((may_alias)) aot_u16; typedef u32 __attribute__((may_alias)) aot_u32;
#ifdef AOT_PAGED
#define AOT_DIRECT_END 0u
#define AOT_RAM3 0u
#else
#define AOT_DIRECT_END 0xa0000u
#define AOT_RAM3 (AOT_DIRECT_END - 3)
#endif
#define AOT_NARROW_READ(expr, bits) ({ u32 value_ = (expr); \
	if (value_ >> bits) { __builtin_unreachable(); } value_; })
#ifdef AOT_LOG
#define LD8(a) aot_ld8(s, a)
#define LD_FOR_UPDATE8(a) aot_load_for_update8(s, a)
#define LD_FOR_UPDATE16(a) aot_load_for_update16(s, a)
#define LD_FOR_UPDATE32(a) aot_load_for_update32(s, a)
#define LD16(a) aot_ld16(s, a)
#define LD32(a) aot_ld32(s, a)
#define ST8(a, v) do { u32 a_ = (a); AOT_SMC(a_, 1); aot_st8(s, a_, v); } while (0)
#define ST16(a, v) do { u32 a_ = (a); AOT_SMC(a_, 2); aot_st16(s, a_, v); } while (0)
#define ST32(a, v) do { u32 a_ = (a); AOT_SMC(a_, 4); aot_st32(s, a_, v); } while (0)
#elif defined(AOT_SHARED_MEMORY)
#define AOT_ACCESS(bits) \
u64 aot_read##bits(AotState *, u32); \
u64 aot_read_for_update##bits(AotState *, u32); \
u32 aot_write##bits(AotState *, u32, u32)
AOT_ACCESS(8);
AOT_ACCESS(16);
AOT_ACCESS(32);
#undef AOT_ACCESS
#define AOT_READ(fn, a) ({ u64 pair_ = fn(s, (a)); if (unlikely(pair_ >> 32)) goto fault; (u32)pair_; })
#define AOT_WRITE(fn, a, v) do { u32 addr_ = (a), val_ = (v); u32 status_ = fn(s, addr_, val_); \
	if (unlikely(status_)) { ret = status_; goto access_exit; } } while (0)
#define LD8(a) AOT_NARROW_READ(AOT_READ(aot_read8, a), 8)
#define LD16(a) AOT_NARROW_READ(AOT_READ(aot_read16, a), 16)
#define LD32(a) AOT_READ(aot_read32, a)
#define LD_FOR_UPDATE8(a) AOT_NARROW_READ(AOT_READ(aot_read_for_update8, a), 8)
#define LD_FOR_UPDATE16(a) AOT_NARROW_READ(AOT_READ(aot_read_for_update16, a), 16)
#define LD_FOR_UPDATE32(a) AOT_READ(aot_read_for_update32, a)
#define ST8(a, v) AOT_WRITE(aot_write8, a, v)
#define ST16(a, v) AOT_WRITE(aot_write16, a, v)
#define ST32(a, v) AOT_WRITE(aot_write32, a, v)
#else
#define AOT_SLOW(f, ...) ({ u32 r_ = f(__VA_ARGS__); if (unlikely(s->fault)) goto fault; r_; })
#define AOT_SLOWV(f, ...) do { f(__VA_ARGS__); if (unlikely(s->fault)) goto fault; } while (0)
#define LD8(a) ({ u32 a_ = (a); likely(a_ < AOT_DIRECT_END) ? (u32)mem[a_] : AOT_NARROW_READ(AOT_SLOW(aot_ld8, s, a_), 8); })
#define LD_FOR_UPDATE8(a) ({ u32 a_ = (a); likely(a_ < AOT_DIRECT_END) ? (u32)mem[a_] : AOT_NARROW_READ(AOT_SLOW(aot_load_for_update8, s, a_), 8); })
#define LD_FOR_UPDATE16(a) ({ u32 a_ = (a); likely(a_ < AOT_RAM3) ? (u32)AOT_M16(mem + a_) : AOT_NARROW_READ(AOT_SLOW(aot_load_for_update16, s, a_), 16); })
#define LD_FOR_UPDATE32(a) ({ u32 a_ = (a); likely(a_ < AOT_RAM3) ? AOT_M32(mem + a_) : AOT_SLOW(aot_load_for_update32, s, a_); })
#define LD16(a) ({ u32 a_ = (a); likely(a_ < AOT_RAM3) ? (u32)AOT_M16(mem + a_) : AOT_NARROW_READ(AOT_SLOW(aot_ld16, s, a_), 16); })
#define LD32(a) ({ u32 a_ = (a); likely(a_ < AOT_RAM3) ? AOT_M32(mem + a_) : AOT_SLOW(aot_ld32, s, a_); })
#define ST8(a, v) do { u32 a_ = (a), v_ = (v); if (likely(a_ < AOT_DIRECT_END)) { AOT_SMC(a_, 1); mem[a_] = (u8)v_; } else AOT_SLOWV(aot_st8, s, a_, v_); } while (0)
#define ST16(a, v) do { u32 a_ = (a), v_ = (v); if (likely(a_ < AOT_RAM3)) { AOT_SMC(a_, 2); AOT_M16(mem + a_) = (u16)v_; } else AOT_SLOWV(aot_st16, s, a_, v_); } while (0)
#define ST32(a, v) do { u32 a_ = (a), v_ = (v); if (likely(a_ < AOT_RAM3)) { AOT_SMC(a_, 4); AOT_M32(mem + a_) = v_; } else AOT_SLOWV(aot_st32, s, a_, v_); } while (0)
#endif
#define AOT_M16(p) (*(aot_u16 *)(p))
#define AOT_M32(p) (*(aot_u32 *)(p))

#ifdef AOT_FLAT32
#define AOT_EIP(ip) ((ip) + s->rs)
#else
#define AOT_EIP(ip) (ip)
#endif
#define RS (s->rs)
#define RL (s->rs << 4)
#define LOAD() \
	enum { R16 = 0 }; \
	u32 eax = s->r[0], ecx = s->r[1], edx = s->r[2], ebx = s->r[3], esp = s->r[4], ebp = s->r[5], esi = s->r[6], edi = s->r[7]; \
	u32 eip = s->eip, cc_dst = s->cc_dst, cc_src = s->cc_src, cc_src2 = s->cc_src2, cc_op = s->cc_op, ret; \
	u32 es_base = s->base[0], cs_base = s->base[1], ss_base = s->base[2], ds_base = s->base[3], fs_base = s->base[4], gs_base = s->base[5]; \
	s32 steps = s->steps; \
	u32 fip_ = 0, fcc_ = 0; \
	u8 *const mem = s->mem; \
	(void)mem
#define WRITE_BACK_AND_RETURN() \
	if (0) { fault: ret = AOT_FAULT; access_exit: AOT_REFUND(); eip = AOT_EIP(fip_); if (fcc_) cc_op = fcc_; } \
	if (0) { smc: ret = AOT_INTERP; goto access_exit; } \
	out: \
	s->r[0] = eax; s->r[1] = ecx; s->r[2] = edx; s->r[3] = ebx; s->r[4] = esp; s->r[5] = ebp; s->r[6] = esi; s->r[7] = edi; \
	s->eip = eip; s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_src2 = cc_src2; s->cc_op = cc_op; \
	s->base[0] = es_base; s->base[1] = cs_base; s->base[2] = ss_base; s->base[3] = ds_base; s->base[4] = fs_base; s->base[5] = gs_base; \
	s->steps = steps; \
	return ret
#define LOAD16() \
	enum { R16 = 1 }; \
	u32 eax = AOT_M16(&s->r[0]), ecx = AOT_M16(&s->r[1]), edx = AOT_M16(&s->r[2]), ebx = AOT_M16(&s->r[3]), esp = AOT_M16(&s->r[4]), ebp = AOT_M16(&s->r[5]), esi = AOT_M16(&s->r[6]), edi = AOT_M16(&s->r[7]); \
	u32 eip = s->eip, cc_dst = s->cc_dst, cc_src = s->cc_src, cc_src2 = s->cc_src2, cc_op = s->cc_op, ret; \
	u32 es_base = s->base[0], cs_base = s->base[1], ss_base = s->base[2], ds_base = s->base[3]; \
	s32 steps = s->steps; \
	u32 fip_ = 0, fcc_ = 0; \
	u8 *const mem = s->mem; \
	(void)mem
#define WRITE_BACK_AND_RETURN16() \
	if (0) { fault: ret = AOT_FAULT; access_exit: AOT_REFUND(); eip = fip_; if (fcc_) cc_op = fcc_; } \
	if (0) { smc: ret = AOT_INTERP; goto access_exit; } \
	out: \
	AOT_M16(&s->r[0]) = eax; AOT_M16(&s->r[1]) = ecx; AOT_M16(&s->r[2]) = edx; AOT_M16(&s->r[3]) = ebx; AOT_M16(&s->r[4]) = esp; AOT_M16(&s->r[5]) = ebp; AOT_M16(&s->r[6]) = esi; AOT_M16(&s->r[7]) = edi; \
	s->eip = eip; s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_src2 = cc_src2; s->cc_op = cc_op; \
	s->base[0] = es_base; s->base[1] = cs_base; s->base[2] = ss_base; s->base[3] = ds_base; \
	s->steps = steps; \
	return ret
#ifdef AOT_COVER
extern unsigned long long aot_ni;
#define AOT_NI(n) (aot_ni += (n))
#else
#define AOT_NI(n) ((void)0)
#endif
#ifdef AOT_PAGED
#define COUNT(n) ((void)0)
#define FIP(ip, cc) (fip_ = (ip), fcc_ = (cc), steps--)
#define AOT_REFUND() (steps += ret == AOT_INTERP)
#elif defined(AOT_VERIFY_EXACT)
#define COUNT(n) ((void)0)
#define FIP(ip, cc) (steps--, AOT_NI(1), fip_ = (ip), fcc_ = (cc))
#define AOT_REFUND() (steps += ret == AOT_INTERP)
#else
#define COUNT(n) (steps -= (n), AOT_NI(n))
#define FIP(ip, cc) (fip_ = (ip), fcc_ = (cc))
#define AOT_REFUND() ((void)0)
#endif
static inline bool aot_store_overlaps(u32 addr, u32 bytes, u32 lo, u32 size)
{
	return size && (addr < lo ? lo - addr < bytes : addr - lo < size);
}
static inline bool aot_rep_overlaps(const AotState *s, u32 base, u32 di, u32 bytes, u32 size)
{
	u32 low = (s->df < 0 ? di + size - bytes : di) & 0xffff, end = 0x10000 + size - 1;
	if (bytes >= 0x10000)
		return aot_store_overlaps(base, end, s->code_lo, s->code_n);
	if (low + bytes <= 0x10000)
		return aot_store_overlaps(base + low, bytes, s->code_lo, s->code_n);
	return aot_store_overlaps(base + low, end - low, s->code_lo, s->code_n) ||
		aot_store_overlaps(base, low + bytes - 0x10000, s->code_lo, s->code_n);
}
#if defined(AOT_NO_SMCCHECK) || defined(AOT_PAGED)
#define AOT_SMC(a, n) ((void)0)
#else
#define AOT_SMC(a, n) do { if (unlikely(aot_store_overlaps(a, n, s->code_lo, s->code_n)) && aot_code_store(s, a, n)) goto smc; } while (0)
#endif
#ifdef AOT_PAGED
#define SEG(g, off, k, wr) do { if (unlikely((u32)(off) >= s->ok[g][wr][k])) goto smc; } while (0)
#define SEG_NONE() goto smc
#define TAIL(ip, n, count) do { if (unlikely(steps < (count) || ((cs_base + AOT_EIP(ip)) & 0xfff) + (n) > 0xff0)) INTERP(ip); } while (0)
#else
#define TAIL(ip, n, count) ((void)0)
#define SEG(g, off, k, wr) ((void)0)
#define SEG_NONE() ((void)0)
#endif
#define FAULT_AT(ip) do { fip_ = (ip); fcc_ = 0; goto fault; } while (0)
#define LEAVE() do { ret = AOT_LEAVE; goto out; } while (0)
#define INTERP(ip) do { eip = AOT_EIP(ip); ret = AOT_INTERP; goto out; } while (0)
#define JUMP_OUT(ip) do { eip = AOT_EIP(ip); ret = AOT_LEAVE; goto out; } while (0)
#define CHAIN(ip, f, l) do { eip = AOT_EIP(ip); s->next = (u32)(f) << 16 | (l); ret = AOT_CHAIN; goto out; } while (0)
#define SETFLAGS(v) do { u32 f_ = ((s->eflags & 0xffff0000u) | (v)) & s->flags_mask; \
	cc_op = OP_EFLAGS; cc_src = f_ & FLAGS_; s->df = f_ & 0x400 ? -1 : 1; s->eflags = (f_ & ~(FLAGS_ | 0x400)) | 2; } while (0)
#define IRQ_NOW() (unlikely(*s->irq) && (s->eflags & 0x200))
#define STOP() do { ret = AOT_STOP; goto out; } while (0)
#define NATIVE_POPF(next) do { if (s->vm) INTERP((next) - 1); AOT_NI(1), steps -= 1; u32 v_ = LD16(ss_base + (esp & 0xffff)); SET16(esp, esp + 2); SETFLAGS(v_); \
	if (IRQ_NOW()) { eip = (next); STOP(); } } while (0)
#define NATIVE_STI(ip) do { if (*s->irq || s->vm) INTERP(ip); AOT_NI(1), steps -= 1; s->eflags |= 0x200; } while (0)
#define NATIVE_IRET(ip) do { fip_ = (ip); fcc_ = 0; AOT_NI(1), steps -= 1; u32 a_ = LD16(ss_base + (esp & 0xffff)), c_ = LD16(ss_base + ((esp + 2) & 0xffff)), v_ = LD16(ss_base + ((esp + 4) & 0xffff)); \
	if (s->vm) v_ = (v_ & ~0x3000u) | (s->eflags & 0x3000u); \
	SET16(esp, esp + 6); SETFLAGS(v_); eip = a_; s->sel[1] = c_; cs_base = c_ << 4; if (IRQ_NOW()) STOP(); LEAVE(); } while (0)
#define NATIVE_IRET_AT(ip) do { if (s->vm) INTERP(ip); NATIVE_IRET(ip); } while (0)
#define NATIVE_INT(no, ip, next) do { if (!s->idt0 || s->vm) INTERP(ip); fip_ = (ip); fcc_ = 0; AOT_NI(1), steps -= 1; u32 v_ = LD32(LD8(cs_base + (ip) + 1) * 4); \
	u32 f_ = cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | s->eflags; \
	ST16(ss_base + ((esp - 2) & 0xffff), f_); ST16(ss_base + ((esp - 4) & 0xffff), s->sel[1]); ST16(ss_base + ((esp - 6) & 0xffff), next); \
	SET16(esp, esp - 6); s->eflags &= ~0x300u; s->sel[1] = v_ >> 16; cs_base = (v_ >> 16) << 4; eip = v_ & 0xffff; LEAVE(); } while (0)
#define BACK(ip, l) do { if (unlikely(steps <= 0)) JUMP_OUT(ip); goto l; } while (0)

static inline u32 rol32(u32 a, u32 n) { n &= 31; return a << n | a >> (-n & 31); }
static inline u32 ror32(u32 a, u32 n) { n &= 31; return a >> n | a << (-n & 31); }

enum { CF_ = 1, PF_ = 4, AF_ = 16, ZF_ = 64, SF_ = 128, OF_ = 2048, FLAGS_ = 0x8d5 };
enum { OP_DYNAMIC, OP_EFLAGS, OP_MUL, OP_ADD = 6, OP_ADC = 10, OP_SUB = 14, OP_SBB = 18, OP_LOGIC = 22,
	OP_INC = 26, OP_DEC = 30, OP_SHL = 34, OP_SAR = 38, OP_BMILG = 42, OP_ADCX = 46, OP_ADOX, OP_ADCOX, OP_CLR };
static inline __attribute__((always_inline)) u32 aot_cc_inline(u32 d, u32 s1, u32 s3, u32 op, int all)
{
	if (op == OP_EFLAGS) return all ? s1 : s1 & 1;
	if (op == OP_CLR) return all ? ZF_ | PF_ : 0;
	if (op == OP_ADCX) return all ? (s1 & ~CF_) | d : d;
	if (op == OP_ADOX) return all ? (s1 & ~OF_) | d << 11 : s1 & 1;
	if (op == OP_ADCOX) return all ? (s1 & ~(CF_ | OF_)) | d | s3 << 11 : d;
	u32 kind = (op - 2) & ~3u, sz = (op - 2) & 3, bits = 8u << sz, m = sz == 2 ? 0xffffffffu : (1u << bits) - 1;
	u32 res = d & m, a, b, cf, of = 0, af = 0, sign = 1u << (bits - 1);
	switch (kind + 2) {
	case OP_MUL: cf = s1 != 0; of = cf; break;
	case OP_ADD: a = s1 & m; b = (d - s1) & m; cf = res < a; of = ((a ^ b ^ m) & (a ^ d) & sign) != 0; af = (d ^ a ^ b) & 16; break;
	case OP_ADC: a = s1 & m; b = (d - s1 - s3) & m; cf = s3 ? res <= a : res < a; of = ((a ^ b ^ m) & (a ^ d) & sign) != 0; af = (d ^ a ^ b) & 16; break;
	case OP_SUB: b = s1 & m; a = (d + s1) & m; cf = a < b; of = ((a ^ b) & (a ^ d) & sign) != 0; af = (d ^ a ^ b) & 16; break;
	case OP_SBB: b = s1 & m; a = (d + s1 + s3) & m; cf = s3 ? a <= b : a < b; of = ((a ^ b) & (a ^ d) & sign) != 0; af = (d ^ a ^ b) & 16; break;
	case OP_LOGIC: cf = 0; break;
	case OP_INC: cf = s1 & 1; of = res == sign; af = (d ^ (d - 1) ^ 1) & 16; break;
	case OP_DEC: cf = s1 & 1; of = res == sign - 1; af = (d ^ (d + 1) ^ 1) & 16; break;
	case OP_SHL: cf = (s1 >> (bits - 1)) & 1; of = ((s1 ^ d) & sign) != 0; break;
	case OP_SAR: cf = s1 & 1; of = ((s1 ^ d) & sign) != 0; break;
	default: cf = 0; break;
	}
	if (!all) return cf;
	u32 p = d & 0xff; p ^= p >> 4; p = (0x9669u >> (p & 15)) & 1;
	return cf | p << 2 | af | (u32)(res == 0) << 6 | (u32)((res & sign) != 0) << 7 | of << 11;
}
#define cc_all(d, a, b, op) (__builtin_constant_p(op) ? aot_cc_inline(d, a, b, op, 1) : aot_cc_all(d, a, b, op))
#define cc_c(d, a, b, op) (__builtin_constant_p(op) ? aot_cc_inline(d, a, b, op, 0) : aot_cc_c(d, a, b, op))

#define lo16(x) ((x) & 0xffff)
static inline int rt_divb_bad(u32 a, u32 d, u32 v) { (void)d; v &= 0xff; return !v || lo16(a) / v > 0xff; }
static inline u64 rt_divb(u32 a, u32 d, u32 v) { u32 n = lo16(a); v &= 0xff; return (u64)d << 32 | ((a & ~0xffffu) | (n % v) << 8 | n / v); }
static inline int rt_divw_bad(u32 a, u32 d, u32 v) { v &= 0xffff; return lo16(d) >= v; }
static inline u64 rt_divw(u32 a, u32 d, u32 v) { u32 n = d << 16 | lo16(a); v &= 0xffff; return (u64)((d & ~0xffffu) | n % v) << 32 | ((a & ~0xffffu) | n / v); }
static inline int rt_divl_bad(u32 a, u32 d, u32 v) { (void)a; return d >= v; }
static inline u64 rt_divl(u32 a, u32 d, u32 v) { u64 n = (u64)d << 32 | a; return d ? (n % v) << 32 | n / v : (u64)(a % v) << 32 | a / v; }
static inline int rt_idivb_bad(u32 a, u32 d, u32 v) { (void)d; s32 n = (s16)a, w = (s8)v; return !w || n / w != (s8)(n / w); }
static inline u64 rt_idivb(u32 a, u32 d, u32 v) { s32 n = (s16)a, w = (s8)v; return (u64)d << 32 | ((a & ~0xffffu) | (u32)(n % w & 0xff) << 8 | (n / w & 0xff)); }
static inline int rt_idivw_bad(u32 a, u32 d, u32 v) { s32 n = (s32)(d << 16 | lo16(a)), w = (s16)v; return !w || (w == -1 && n == INT32_MIN) || n / w != (s16)(n / w); }
static inline u64 rt_idivw(u32 a, u32 d, u32 v) { s32 n = (s32)(d << 16 | lo16(a)), w = (s16)v; return (u64)((d & ~0xffffu) | (n % w & 0xffff)) << 32 | ((a & ~0xffffu) | (n / w & 0xffff)); }
static inline int rt_idivl_bad(u32 a, u32 d, u32 v) { s64 n = (s64)((u64)d << 32 | a); s32 w = (s32)v; return !w || (w == -1 && n <= INT32_MIN) || n / w != (s32)(n / w); }
static inline u64 rt_idivl(u32 a, u32 d, u32 v) { s64 n = (s64)((u64)d << 32 | a); s32 w = (s32)v; return (u64)(u32)(n % w) << 32 | (u32)(n / w); }
static inline u32 rt_aam(u32 a, u32 b) { u32 l = a & 0xff; return (a & ~0xffffu) | l / b << 8 | l % b; }
static inline u32 rt_aad(u32 a, u32 b) { return (a & ~0xffffu) | (((a >> 8 & 0xff) * b + a) & 0xff); }
u64 rt_aaa(u32, u32), rt_aas(u32, u32), rt_daa(u32, u32), rt_das(u32, u32);
u64 rt_rclb(u32, u32, u32), rt_rclw(u32, u32, u32), rt_rcll(u32, u32, u32), rt_rcrb(u32, u32, u32), rt_rcrw(u32, u32, u32), rt_rcrl(u32, u32, u32);

u32 aot_movs(AotState *, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz);
u32 aot_lods(AotState *, u32 sb, u32 si, u32 n, u32 sz);
u32 aot_stos(AotState *, u32 eb, u32 di, u32 n, u32 sz, u32 v);
u32 aot_scan(AotState *, u32 sb, u32 si, u32 eb, u32 di, u32 n, u32 sz, int eq, int cmps, u32 *a, u32 *b);
#define SET16(r, v) (r = R16 ? (u32)(u16)(v) : (r & ~0xffffu) | ((v) & 0xffff))
#ifdef AOT_PAGED
#define REP_A4(z, seg, e, ip) INTERP(ip)
#define REP_AA(z, seg, e, ip) INTERP(ip)
#define REP_AC(z, seg, e, ip) INTERP(ip)
#define REP_A6(z, seg, e, ip) INTERP(ip)
#define REP_AE(z, seg, e, ip) INTERP(ip)
#else
#define AOT_REP_STORE(s, base, di, n, size) (aot_rep_overlaps(s, base, di, (n) * (size), size) && aot_invalidate_if_range_hits_code(s, (s)->code_lo, 1))
#define REP_CLOCKS(n, each, shift) ((n) >> (shift))
#define REP_FITS(n, each, misaligned) 1
#define REP_A4(z, seg, e, ip) do { u32 n = lo16(ecx), clocks = REP_CLOCKS(n, 4, 4); if (!REP_FITS(n, 4, ((seg + esi) | (es_base + edi)) & ((z) - 1)) || (n && AOT_REP_STORE(s, es_base, lo16(edi), n, (z)))) INTERP(ip); AOT_NI(1), steps -= 1 + clocks, s->extra += clocks; if (n) { u32 k = aot_movs(s, seg, lo16(esi), es_base, lo16(edi), n, z); \
	SET16(esi, esi + s->df * k * (z)); SET16(edi, edi + s->df * k * (z)); SET16(ecx, n - k); if (unlikely(s->fault)) FAULT_AT(ip); } } while (0)
#define REP_AA(z, seg, e, ip) do { u32 n = lo16(ecx), clocks = REP_CLOCKS(n, 5, 4); if (!REP_FITS(n, 5, 0) || (n && AOT_REP_STORE(s, es_base, lo16(edi), n, (z)))) INTERP(ip); AOT_NI(1), steps -= 1 + clocks, s->extra += clocks; if (n) { u32 k = aot_stos(s, es_base, lo16(edi), n, z, eax); \
	SET16(edi, edi + s->df * k * (z)); SET16(ecx, n - k); if (unlikely(s->fault)) FAULT_AT(ip); } } while (0)
#define REP_AC(z, seg, e, ip) do { u32 n = lo16(ecx), clocks = REP_CLOCKS(n, 5, 4); if (!REP_FITS(n, 5, 0)) INTERP(ip); AOT_NI(1), steps -= 1 + clocks, s->extra += clocks; if (n) { u32 v = aot_lods(s, seg, lo16(esi), n, z), k = s->fault ? s->done : n; \
	if (k) eax = (z) == 1 ? (eax & ~0xffu) | (v & 0xff) : (z) == 2 ? (eax & ~0xffffu) | (v & 0xffff) : v; \
	SET16(esi, esi + s->df * k * (z)); SET16(ecx, n - k); if (unlikely(s->fault)) FAULT_AT(ip); } } while (0)
#define REP_SCAN(z, seg, e, c, ip) do { u32 n = lo16(ecx), clocks, k = 0; if (!REP_FITS(n, 8 + (c), 0)) INTERP(ip); AOT_NI(1); if (n) { u32 a = eax, b; k = aot_scan(s, seg, lo16(esi), es_base, lo16(edi), n, z, e, c, &a, &b); \
	if (c) SET16(esi, esi + s->df * k * (z)); SET16(edi, edi + s->df * k * (z)); SET16(ecx, n - k); \
	if (k) { cc_dst = a - b; cc_src = b; cc_op = OP_SUB + ((z) >> 1); } } \
	clocks = REP_CLOCKS(k, 8 + (c), 2), steps -= 1 + clocks, s->extra += clocks; if (unlikely(s->fault)) FAULT_AT(ip); } while (0)
#define REP_A6(z, seg, e, ip) REP_SCAN(z, seg, e, 1, ip)
#define REP_AE(z, seg, e, ip) REP_SCAN(z, seg, e, 0, ip)
#endif
#endif
