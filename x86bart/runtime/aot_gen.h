#ifndef AOT_GEN_H
#define AOT_GEN_H
#include <stdint.h>
#include <stdbool.h>
typedef uint8_t u8; typedef uint16_t u16; typedef uint32_t u32; typedef uint64_t u64;
typedef int8_t s8; typedef int16_t s16; typedef int32_t s32; typedef int64_t s64;
typedef struct AotState {
	u32 r[8], eip, cc_dst, cc_src, cc_src2, cc_op, base[6], sel[6], eflags, next;
	s32 steps, df;
	u32 rs, ram_end, store_from, ok[6][2][3], object[4];
	u8 *mem;
} AotState;
enum { AOT_AT_DF = 112, AOT_AT_MEM = 288 };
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
enum AotExit { AOT_CONTINUE, AOT_CHAIN, AOT_INTERP, AOT_LEAVE };
#ifndef likely
#define likely(x) __builtin_expect(!!(x), 1)
#define unlikely(x) __builtin_expect(!!(x), 0)
#endif

#define AOT_RESULT(value, status) ((u64)(status) << 32 | (u32)(value))
u64 aot_read8(AotState *, u32), aot_read16(AotState *, u32), aot_read32(AotState *, u32);
u64 aot_modify8(AotState *, u32), aot_modify16(AotState *, u32), aot_modify32(AotState *, u32);
u32 aot_write8(AotState *, u32, u32), aot_write16(AotState *, u32, u32), aot_write32(AotState *, u32, u32);
u32 aot_cc_all(u32, u32, u32, u32), aot_cc_c(u32, u32, u32, u32);

typedef struct __attribute__((packed)) { u16 v; } AotU16;
typedef struct __attribute__((packed)) { u32 v; } AotU32;
typedef u16 __attribute__((may_alias)) aot_u16; typedef u32 __attribute__((may_alias)) aot_u32;
#define AOT_NARROW_READ(expr, bits) ({ u32 value_ = (expr); \
	if (value_ >> bits) { __builtin_unreachable(); } value_; })
#define AOT_READ(fn, a) ({ u64 result_ = fn(s, a); if (unlikely(result_ >> 32)) goto interp; (u32)result_; })
#define AOT_WRITE(fn, a, v) do { if (unlikely(fn(s, a, v))) goto interp; } while (0)
#ifdef AOT_BANK
#define AOT_STORE_TO (*(const aot_u32 *)((const u8 *)s + AOT_AT_STORE_TO))
#elif !defined(AOT_STORE_TO)
#define AOT_STORE_TO ram_end
#endif
#if defined(AOT_BANK) && defined(AOT_FLAT32)
#define AOT_WORD(at) (*(const aot_u32 *)((const u8 *)s + (at)))
#define AOT_LOAD(fn, a, cell) ({ const u32 a_ = (a) - open_from; const u8 *const mem = open_at; likely(a_ < open_bytes) ? (u32)cell : AOT_READ(fn, a_ + open_from); })
#define AOT_STORE(fn, a, v, cell) do { const u32 a_ = (a) - open_from, v_ = (v); u8 *const mem = open_at; if (likely(a_ < open_bytes)) cell = v_; else AOT_WRITE(fn, a_ + open_from, v_); } while (0)
#elif defined(AOT_LOG) || defined(AOT_PAGED) || defined(AOT_SELECTORS)
#define AOT_LOAD(fn, a, cell) AOT_READ(fn, a)
#define AOT_STORE(fn, a, v, cell) AOT_WRITE(fn, a, v)
#else
#define AOT_LOAD(fn, a, cell) ({ u32 a_ = (a); likely(a_ < ram_end) ? (u32)cell : AOT_READ(fn, a_); })
#define AOT_STORE(fn, a, v, cell) do { u32 a_ = (a), v_ = (v); if (likely(a_ < AOT_STORE_TO && a_ >= store_from)) cell = v_; else AOT_WRITE(fn, a_, v_); } while (0)
#endif
#define LD8(a) AOT_NARROW_READ(AOT_LOAD(aot_read8, a, mem[a_]), 8)
#define LD16(a) AOT_NARROW_READ(AOT_LOAD(aot_read16, a, AOT_M16(mem + a_)), 16)
#define LD32(a) AOT_LOAD(aot_read32, a, AOT_M32(mem + a_))
#define LD_FOR_UPDATE8(a) AOT_NARROW_READ(AOT_LOAD(aot_modify8, a, mem[a_]), 8)
#define LD_FOR_UPDATE16(a) AOT_NARROW_READ(AOT_LOAD(aot_modify16, a, AOT_M16(mem + a_)), 16)
#define LD_FOR_UPDATE32(a) AOT_LOAD(aot_modify32, a, AOT_M32(mem + a_))
#define ST8(a, v) AOT_STORE(aot_write8, a, v, mem[a_])
#define ST16(a, v) AOT_STORE(aot_write16, a, v, AOT_M16(mem + a_))
#define ST32(a, v) AOT_STORE(aot_write32, a, v, AOT_M32(mem + a_))
#define AOT_M16(p) (*(aot_u16 *)(p))
#define AOT_M32(p) (*(aot_u32 *)(p))

#ifdef AOT_BANK
enum { AOT_AT_OPEN = 520, AOT_AT_STORE_TO = 672 };
#define AOT_OPEN() const u32 open_from = AOT_WORD(AOT_AT_OPEN), open_bytes = AOT_WORD(AOT_AT_OPEN + 4); u8 *const open_at = open_from + (u8 *)AOT_WORD(AOT_AT_OPEN + 8)
#else
#define AOT_OPEN() ((void)0)
#endif
#ifdef AOT_FLAT32
#define AOT_EIP(ip) ((ip) + s->rs)
#define AOT_OBJECTS() \
	const u32 object0 = s->object[0], object1 = s->object[1], object2 = s->object[2], object3 = s->object[3]; \
	(void)object0, (void)object1, (void)object2, (void)object3; \
	AOT_OPEN()
#else
#define AOT_OBJECTS() ((void)0)
#define AOT_EIP(ip) (ip)
#endif
#define RS (s->rs)
#define RL (s->rs << 4)
#define LOAD() \
	u32 eax = s->r[0], ecx = s->r[1], edx = s->r[2], ebx = s->r[3], esp = s->r[4], ebp = s->r[5], esi = s->r[6], edi = s->r[7]; \
	u32 eip = s->eip, cc_dst = s->cc_dst, cc_src = s->cc_src, cc_src2 = s->cc_src2, cc_op = s->cc_op, ret; \
	u32 es_base = s->base[0], cs_base = s->base[1], ss_base = s->base[2], ds_base = s->base[3], fs_base = s->base[4], gs_base = s->base[5]; \
	s32 steps = s->steps; \
	u32 fip_ = 0, fcc_ = 0, left_ = 0; (void)left_; \
	u8 *const mem = s->mem; \
	const u32 ram_end = s->ram_end, store_from = s->store_from; \
	(void)mem, (void)ram_end, (void)store_from; \
	AOT_OBJECTS()
#define AOT_IGNORED 0
#define AOT_IGNORE(v) ((void)(v))
#define WRITE_BACK_AND_RETURN() \
	if (0) { interp: ret = AOT_INTERP; AOT_REFUND(); eip = AOT_EIP(fip_); if (fcc_) cc_op = fcc_; } \
	out: \
	s->r[0] = eax; s->r[1] = ecx; s->r[2] = edx; s->r[3] = ebx; s->r[4] = esp; s->r[5] = ebp; s->r[6] = esi; s->r[7] = edi; \
	s->eip = eip; s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_src2 = cc_src2; s->cc_op = cc_op; \
	s->base[0] = es_base; s->base[1] = cs_base; s->base[2] = ss_base; s->base[3] = ds_base; s->base[4] = fs_base; s->base[5] = gs_base; \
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
#define AOT_REFUND() (steps++)
#elif defined(AOT_VERIFY_EXACT)
#define COUNT(n) ((void)0)
#define FIP(ip, cc) (steps--, AOT_NI(1), fip_ = (ip), fcc_ = (cc))
#define AOT_REFUND() (steps++)
#else
#define COUNT(n) (steps -= (n), AOT_NI(n))
#define FIP(ip, cc) (fip_ = (ip), fcc_ = (cc))
#ifdef AOT_BANK
#define AOT_REFUND() (steps += left_)
#else
#define AOT_REFUND() ((void)0)
#endif
#endif
#ifdef AOT_BANK
#define LEFT(n) (left_ = (n))
#define INTERP(ip) do { eip = AOT_EIP(ip); steps += left_; ret = AOT_INTERP; goto out; } while (0)
#define CHAIN(ip, f, l) JUMP_OUT(ip)
#else
#define LEFT(n) ((void)0)
#define INTERP(ip) do { eip = AOT_EIP(ip); ret = AOT_INTERP; goto out; } while (0)
#define CHAIN(ip, f, l) do { eip = AOT_EIP(ip); s->next = (u32)(f) << 16 | (l); ret = AOT_CHAIN; goto out; } while (0)
#endif
#if defined(AOT_BANK) && (defined(AOT_FLAT32) || defined(AOT_SELECTORS))
#define TAIL(ip, n, count) ((void)0)
#define SEG(g, off, k, wr) do { if (unlikely((u32)(off) >= s->ok[g][wr][k])) goto interp; } while (0)
#define SEG_NONE() goto interp
#elif defined(AOT_PAGED)
#define SEG(g, off, k, wr) do { if (unlikely((u32)(off) >= s->ok[g][wr][k])) goto interp; } while (0)
#define SEG_NONE() goto interp
#define TAIL(ip, n, count) do { if (unlikely(steps < (count) || ((cs_base + AOT_EIP(ip)) & 0xfff) + (n) > 0xff0)) INTERP(ip); } while (0)
#else
#define TAIL(ip, n, count) ((void)0)
#define SEG(g, off, k, wr) ((void)0)
#define SEG_NONE() ((void)0)
#endif
#ifdef AOT_BANK
#define AOT_NEXT AOT_CONTINUE
#else
#define AOT_NEXT AOT_LEAVE
#endif
#define LEAVE() do { ret = AOT_NEXT; goto out; } while (0)
#define JUMP_OUT(ip) do { eip = AOT_EIP(ip); ret = AOT_NEXT; goto out; } while (0)
#define SET_FLAGS(v) do { ret = aot_set_flags(s, v); if (unlikely(ret == AOT_INTERP)) goto interp; cc_op = s->cc_op; cc_src = s->cc_src; } while (0)
#define NATIVE_POPF(next) do { FIP((next) - 1, 0); u32 v_ = LD16(ss_base + (esp & 0xffff)); SET_FLAGS(v_); SET16(esp, esp + 2); \
	COUNT(1); if (unlikely(ret)) { eip = (next); goto out; } } while (0)
#define NATIVE_STI(ip) do { FIP(ip, 0); const u32 was_ = s->eflags; \
	if (unlikely(aot_set_flags(s, cc_all(cc_dst, cc_src, cc_src2, cc_op) | (s->df & 0x400) | was_ | 0x200))) { s->eflags = was_; goto interp; } COUNT(1); } while (0)
#define NATIVE_IRET(ip) do { FIP(ip, 0); u32 a_ = LD16(ss_base + (esp & 0xffff)), c_ = LD16(ss_base + ((esp + 2) & 0xffff)), v_ = LD16(ss_base + ((esp + 4) & 0xffff)); \
	SET_FLAGS(v_); SET16(esp, esp + 6); eip = a_; s->sel[1] = c_; cs_base = c_ << 4; COUNT(1); ret = AOT_LEAVE; goto out; } while (0)
#define NATIVE_INT(no, ip, next) do { FIP(ip, 0); u32 v_ = LD8(cs_base + (ip) + 1); \
	s->r[4] = esp; s->base[2] = ss_base; s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_src2 = cc_src2; s->cc_op = cc_op; s->eip = (next); \
	ret = aot_interrupt(s, v_); if (unlikely(ret == AOT_INTERP)) goto interp; \
	esp = s->r[4]; cs_base = s->base[1]; eip = s->eip; COUNT(1); goto out; } while (0)
#define PORT_READ(size, port, next) do { s->steps = steps; const u64 got_ = aot_port_read(s, (port) & 0xffff, size); \
	ret = got_ >> 32; if (unlikely(ret == AOT_INTERP)) goto interp; \
	eax = (size) == 4 ? (u32)got_ : (size) == 2 ? (eax & 0xffff0000u) | (u16)got_ : (eax & 0xffffff00u) | (u8)got_; \
	if (unlikely(ret)) { eip = AOT_EIP(next); goto out; } } while (0)
#define PORT_WRITE(size, port, next) do { s->steps = steps; ret = aot_port_write(s, (port) & 0xffff, eax, size); \
	if (unlikely(ret == AOT_INTERP)) goto interp; if (unlikely(ret)) { eip = AOT_EIP(next); goto out; } } while (0)
#define SYSTEM_CLI() do { if (((s->sel[1] & 3) > (s->eflags >> 12 & 3))) goto interp; s->eflags &= ~0x200u; } while (0)
#define SYSTEM(op, a, b, next) do { const u32 a_ = (a), b_ = (b); \
	s->r[0] = eax; s->r[1] = ecx; s->r[2] = edx; s->r[3] = ebx; s->r[4] = esp; s->r[5] = ebp; s->r[6] = esi; s->r[7] = edi; \
	s->base[0] = es_base; s->base[2] = ss_base; s->base[3] = ds_base; s->base[4] = fs_base; s->base[5] = gs_base; \
	s->eip = AOT_EIP(next); s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_src2 = cc_src2; s->cc_op = fcc_ ? fcc_ : cc_op; s->steps = steps; \
	ret = aot_system(s, op, a_, b_); if (unlikely(ret == AOT_INTERP)) goto interp; if (ret) return ret; \
	cc_dst = s->cc_dst; cc_src = s->cc_src; cc_src2 = s->cc_src2; if (!fcc_) cc_op = s->cc_op; esp = s->r[4]; \
	es_base = s->base[0]; ss_base = s->base[2]; ds_base = s->base[3]; fs_base = s->base[4]; gs_base = s->base[5]; } while (0)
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
#ifdef AOT_BANK
bool aot_divl(u32 *, u32 *, u32), aot_idivl(u32 *, u32 *, u32);
static inline u64 rt_divl(u32 a, u32 d, u32 v) { aot_divl(&a, &d, v); return (u64)d << 32 | a; }
static inline int rt_idivl_bad(u32 a, u32 d, u32 v) { return !aot_idivl(&a, &d, v); }
static inline u64 rt_idivl(u32 a, u32 d, u32 v) { aot_idivl(&a, &d, v); return (u64)d << 32 | a; }
#else
static inline u64 rt_divl(u32 a, u32 d, u32 v) { u64 n = (u64)d << 32 | a; return d ? (n % v) << 32 | n / v : (u64)(a % v) << 32 | a / v; }
static inline int rt_idivl_bad(u32 a, u32 d, u32 v) { s64 n = (s64)((u64)d << 32 | a); s32 w = (s32)v; return !w || (w == -1 && n <= INT32_MIN) || n / w != (s32)(n / w); }
static inline u64 rt_idivl(u32 a, u32 d, u32 v) { s64 n = (s64)((u64)d << 32 | a); s32 w = (s32)v; return (u64)(u32)(n % w) << 32 | (u32)(n / w); }
#endif
static inline int rt_idivb_bad(u32 a, u32 d, u32 v) { (void)d; s32 n = (s16)a, w = (s8)v; return !w || n / w != (s8)(n / w); }
static inline u64 rt_idivb(u32 a, u32 d, u32 v) { s32 n = (s16)a, w = (s8)v; return (u64)d << 32 | ((a & ~0xffffu) | (u32)(n % w & 0xff) << 8 | (n / w & 0xff)); }
static inline int rt_idivw_bad(u32 a, u32 d, u32 v) { s32 n = (s32)(d << 16 | lo16(a)), w = (s16)v; return !w || (w == -1 && n == INT32_MIN) || n / w != (s16)(n / w); }
static inline u64 rt_idivw(u32 a, u32 d, u32 v) { s32 n = (s32)(d << 16 | lo16(a)), w = (s16)v; return (u64)((d & ~0xffffu) | (n % w & 0xffff)) << 32 | ((a & ~0xffffu) | (n / w & 0xffff)); }
static inline u32 rt_aam(u32 a, u32 b) { u32 l = a & 0xff; return (a & ~0xffffu) | l / b << 8 | l % b; }
static inline u32 rt_aad(u32 a, u32 b) { return (a & ~0xffffu) | (((a >> 8 & 0xff) * b + a) & 0xff); }
u64 rt_aaa(u32, u32), rt_aas(u32, u32), rt_daa(u32, u32), rt_das(u32, u32);
u64 rt_rclb(u32, u32, u32), rt_rclw(u32, u32, u32), rt_rcll(u32, u32, u32), rt_rcrb(u32, u32, u32), rt_rcrw(u32, u32, u32), rt_rcrl(u32, u32, u32);

#define SET16(r, v) (r = (r & ~0xffffu) | ((v) & 0xffff))
#define AOT_REPEAT_WIDE 0x20000u
#define AOT_REPEAT_CHECKED 0x40000u
#define AOT_REPEAT(kind, size, segment, equal) (((kind) & 0xffu) | (size) << 8 | (segment) << 12 | (equal) << 16 | ((kind) & 0x100u) << 9)
u64 aot_port_read(AotState *, u32 port, u32 size);
u32 aot_port_write(AotState *, u32 port, u32 value, u32 size);
u32 aot_repeat(AotState *, u32 op), aot_set_flags(AotState *, u32 flags), aot_interrupt(AotState *, u32 vector), aot_system(AotState *, u32 op, u32 a, u32 b);
#define REP_SLOT(op, seg, ip) do { \
	s->r[0] = eax; s->r[1] = ecx; s->r[2] = edx; s->r[6] = esi; s->r[7] = edi; s->base[0] = es_base; s->base[(op) >> 12 & 15] = seg; \
	s->cc_dst = cc_dst; s->cc_src = cc_src; s->cc_op = cc_op; s->steps = steps; \
	ret = aot_repeat(s, op); \
	eax = s->r[0]; ecx = s->r[1]; esi = s->r[6]; edi = s->r[7]; \
	cc_dst = s->cc_dst; cc_src = s->cc_src; cc_op = s->cc_op; steps = s->steps; \
	if (unlikely(ret)) INTERP(ip); AOT_NI(1); } while (0)
#endif
