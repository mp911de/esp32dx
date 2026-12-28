#include "aot_gen.h"
u32 aot_cc_all(u32 d, u32 a, u32 b, u32 op) { return aot_cc_inline(d, a, b, op, 1); }
u32 aot_cc_c(u32 d, u32 a, u32 b, u32 op) { return aot_cc_inline(d, a, b, op, 0); }
#define PACK(fl) ((u64)(fl) << 32)
#if defined(AOT_SHARED_MEMORY) && !defined(AOT_LOG)
#define READ(fn, slow, bound, cell, type) \
u64 fn(AotState *s, u32 a) { \
	if (a < (bound)) return cell; \
	u32 v = (type)slow(s, a); \
	return v | PACK(s->fault); \
}
#define ACCESS(bits, bound, cell) \
READ(aot_read##bits, aot_ld##bits, bound, cell, u##bits) \
READ(aot_read_for_update##bits, aot_load_for_update##bits, bound, cell, u##bits) \
u32 aot_write##bits(AotState *s, u32 a, u32 v) { \
	if (a < (bound)) { \
		AOT_SMC(a, bits / 8); \
		cell = (u##bits)v; \
		return 0; \
	} \
	aot_st##bits(s, a, v); \
	return s->fault ? AOT_FAULT : 0; \
	smc: return AOT_INTERP; \
}
ACCESS(8, AOT_DIRECT_END, s->mem[a])
ACCESS(16, AOT_DIRECT_END - 3, AOT_M16(s->mem + a))
ACCESS(32, AOT_DIRECT_END - 3, AOT_M32(s->mem + a))
#undef ACCESS
#undef READ
#endif
static u32 pf(u32 p) { p &= 0xff; p ^= p >> 4; return ((0x9669u >> (p & 15)) & 1) << 2; }
u64 rt_aaa(u32 eax, u32 f) { u32 al = eax & 0xff, ah = eax >> 8 & 0xff, c = al > 0xf9;
	if ((al & 15) > 9 || (f & AF_)) { al = (al + 6) & 15; ah = (ah + 1 + c) & 0xff; f |= CF_ | AF_; } else { f &= ~(CF_ | AF_); al &= 15; }
	return PACK(f) | (eax & ~0xffffu) | ah << 8 | al; }
u64 rt_aas(u32 eax, u32 f) { u32 al = eax & 0xff, ah = eax >> 8 & 0xff, c = al < 6;
	if ((al & 15) > 9 || (f & AF_)) { al = (al - 6) & 15; ah = (ah - 1 - c) & 0xff; f |= CF_ | AF_; } else { f &= ~(CF_ | AF_); al &= 15; }
	return PACK(f) | (eax & ~0xffffu) | ah << 8 | al; }
u64 rt_daa(u32 eax, u32 f) { u32 old = eax & 0xff, al = old, r = 0;
	if ((al & 15) > 9 || (f & AF_)) { al = (al + 6) & 0xff; r |= AF_; }
	if (old > 0x99 || (f & CF_)) { al = (al + 0x60) & 0xff; r |= CF_; }
	return PACK(r | (al == 0) << 6 | pf(al) | (al & 0x80)) | (eax & ~0xffu) | al; }
u64 rt_das(u32 eax, u32 f) { u32 old = eax & 0xff, al = old, r = 0;
	if ((al & 15) > 9 || (f & AF_)) { r |= AF_; if (al < 6 || (f & CF_)) r |= CF_; al = (al - 6) & 0xff; }
	if (old > 0x99 || (f & CF_)) { al = (al - 0x60) & 0xff; r |= CF_; }
	return PACK(r | (al == 0) << 6 | pf(al) | (al & 0x80)) | (eax & ~0xffu) | al; }
#define ROT(NAME, BITS, MASK, T) \
u64 rt_rcl##NAME(u32 v, u32 n, u32 f) { n &= 31; while (n > BITS) n -= BITS + 1; if (!n) return PACK(f) | v; T x = (T)(f & 1) << BITS | (v & MASK); \
	x = (x << n | x >> (BITS + 1 - n)); u32 r = (u32)x & MASK, c = (u32)(x >> BITS) & 1; \
	return PACK((f & ~(CF_ | OF_)) | c | (((v ^ r) >> (BITS - 1)) & 1) << 11) | r; } \
u64 rt_rcr##NAME(u32 v, u32 n, u32 f) { n &= 31; while (n > BITS) n -= BITS + 1; if (!n) return PACK(f) | v; T x = (T)(f & 1) << BITS | (v & MASK); \
	x = (x >> n | x << (BITS + 1 - n)); u32 r = (u32)x & MASK, c = (u32)(x >> BITS) & 1; \
	return PACK((f & ~(CF_ | OF_)) | c | (((v ^ r) >> (BITS - 1)) & 1) << 11) | r; }
ROT(b, 8, 0xffu, u32) ROT(w, 16, 0xffffu, u32) ROT(l, 32, 0xffffffffu, u64)
