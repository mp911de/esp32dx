#ifndef BART_SEM_H
#define BART_SEM_H

#include <assert.h>
#include <stdbool.h>
#include <stdint.h>

#include "../ccop.h"

typedef enum {
	SEM_NEVER,
	SEM_ALWAYS,
	SEM_EQ,
	SEM_NE,
	SEM_LT,
	SEM_GE,
	SEM_LE,
	SEM_GT,
	SEM_LTU,
	SEM_GEU,
	SEM_LEU,
	SEM_GTU
} SemCond;

uint32_t nondet_u32(void);
uint64_t nondet_u64(void);

static inline uint64_t sem_truncate(int w, uint64_t a) {
	return w == 64 ? a : (uint32_t)a;
}
static inline uint64_t sem_low_mask(unsigned len) {
	return len == 64 ? ~0ull : (1ull << len) - 1;
}

static inline uint64_t sem_add(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a + b);
}
static inline uint64_t sem_sub(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a - b);
}
static inline uint64_t sem_mul(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a * b);
}
static inline uint64_t sem_and(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a & b);
}
static inline uint64_t sem_or(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a | b);
}
static inline uint64_t sem_xor(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a ^ b);
}
static inline uint64_t sem_andc(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a & ~b);
}
static inline uint64_t sem_orc(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a | ~b);
}
static inline uint64_t sem_eqv(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, ~(a ^ b));
}

static inline uint64_t sem_shl(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a << (b & (unsigned)(w - 1)));
}
static inline uint64_t sem_shr(int w, uint64_t a, uint64_t b) {
	return sem_truncate(w, a) >> (b & (unsigned)(w - 1));
}

static inline uint64_t sem_sar(int w, uint64_t a, uint64_t b) {
	return w == 64 ? (uint64_t)((int64_t)a >> (b & 63))
				   : (uint32_t)((int32_t)(uint32_t)a >> (b & 31));
}

static inline uint64_t sem_rotl(int w, uint64_t a, uint64_t b) {
	uint32_t x = (uint32_t)a, n = (uint32_t)b & 31;
	return sem_truncate(w, (uint32_t)(x << n | x >> (-n & 31)));
}

static inline uint64_t sem_rotr(int w, uint64_t a, uint64_t b) {
	uint32_t x = (uint32_t)a, n = (uint32_t)b & 31;
	return sem_truncate(w, (uint32_t)(x >> n | x << (-n & 31)));
}

static inline uint64_t sem_clz(int w, uint64_t a, uint64_t b) {
	return sem_truncate(
		w, sem_truncate(w, a) ? (uint32_t)__builtin_clz((uint32_t)a) : b);
}

static inline uint64_t sem_ctz(int w, uint64_t a, uint64_t b) {
	return sem_truncate(
		w, sem_truncate(w, a) ? (uint32_t)__builtin_ctz((uint32_t)a) : b);
}

static inline uint64_t sem_mov(int w, uint64_t a) { return sem_truncate(w, a); }
static inline uint64_t sem_not(int w, uint64_t a) {
	return sem_truncate(w, ~a);
}
static inline uint64_t sem_neg(int w, uint64_t a) {
	return sem_truncate(w, -a);
}
static inline uint64_t sem_sext8(int w, uint64_t a) {
	return sem_truncate(w, (uint64_t)(int64_t)(int8_t)a);
}
static inline uint64_t sem_sext16(int w, uint64_t a) {
	return sem_truncate(w, (uint64_t)(int64_t)(int16_t)a);
}
static inline uint64_t sem_sext32(int w, uint64_t a) {
	return sem_truncate(w, (uint64_t)(int64_t)(int32_t)a);
}
static inline uint64_t sem_zext8(int w, uint64_t a) {
	return sem_truncate(w, (uint8_t)a);
}
static inline uint64_t sem_zext16(int w, uint64_t a) {
	return sem_truncate(w, (uint16_t)a);
}
static inline uint64_t sem_zext32(int w, uint64_t a) {
	return sem_truncate(w, (uint32_t)a);
}
static inline uint64_t sem_lo32(int w, uint64_t a) {
	return sem_truncate(w, (uint32_t)a);
}
static inline uint64_t sem_hi32(int w, uint64_t a) {
	return sem_truncate(w, (uint32_t)(a >> 32));
}
static inline uint64_t sem_bswap32(int w, uint64_t a) {
	return sem_truncate(w, __builtin_bswap32((uint32_t)a));
}

static inline uint64_t sem_extract(int w, uint64_t a, unsigned pos,
								   unsigned len) {
	return (sem_truncate(w, a) >> pos) & sem_low_mask(len);
}

static inline uint64_t sem_sextract(int w, uint64_t a, unsigned pos,
									unsigned len) {
	return sem_sar(w, sem_shl(w, a, (unsigned)w - pos - len),
				   (unsigned)w - len);
}

static inline uint64_t sem_deposit(int w, uint64_t a, uint64_t b, unsigned pos,
								   unsigned len) {
	uint64_t mask = sem_low_mask(len) << pos;
	return sem_truncate(w, (a & ~mask) | ((b << pos) & mask));
}

static inline uint64_t sem_extract2(int w, uint64_t a, uint64_t b,
									unsigned pos) {
	return sem_truncate(w, (uint32_t)((b << 32 | (uint32_t)a) >> pos));
}

static inline bool sem_cond(int w, SemCond c, uint64_t a, uint64_t b) {
	uint64_t x = sem_truncate(w, a), y = sem_truncate(w, b);
	int64_t sx = (int64_t)(w == 64 ? x : sem_sext32(64, x)),
			sy = (int64_t)(w == 64 ? y : sem_sext32(64, y));
	switch (c) {
		case SEM_NEVER:
			return false;
		case SEM_ALWAYS:
			return true;
		case SEM_EQ:
			return x == y;
		case SEM_NE:
			return x != y;
		case SEM_LT:
			return sx < sy;
		case SEM_GE:
			return sx >= sy;
		case SEM_LE:
			return sx <= sy;
		case SEM_GT:
			return sx > sy;
		case SEM_LTU:
			return x < y;
		case SEM_GEU:
			return x >= y;
		case SEM_LEU:
			return x <= y;
		case SEM_GTU:
			return x > y;
	}
	return false;
}

static inline uint64_t sem_setcond(int w, SemCond c, uint64_t a, uint64_t b) {
	return sem_cond(w, c, a, b);
}

static inline uint64_t sem_movcond(int w, SemCond c, uint64_t a, uint64_t b,
								   uint64_t yes, uint64_t no) {
	return sem_truncate(w, sem_cond(w, c, a, b) ? yes : no);
}

static inline uint32_t sem_parity(uint32_t value) {
	uint32_t bits = value & 0xff;
	bits ^= bits >> 4;
	return (0x9669u >> (bits & 15) & 1) << 2;
}

static inline uint32_t sem_sign_to_of(uint32_t value, unsigned bits) {
	return (value >> (bits - 1) & 1) << 11;
}

static inline uint32_t sem_sized_flags(unsigned kind, unsigned bits,
									   uint32_t dst, uint32_t src1,
									   uint32_t src2) {
	uint32_t mask = bits == 32 ? ~0u : (1u << bits) - 1,
			 sign = 1u << (bits - 1);
	uint32_t result = dst & mask, first = src1 & mask, carry = src2 & mask;
	uint32_t zero = (uint32_t)(result == 0) << 6,
			 negative = (result >> (bits - 8)) & 0x80,
			 parity = sem_parity(result), other = 0;
	switch (kind) {
		case CC_OP_MULB:
			return (uint32_t)(src1 != 0) | parity | zero | negative |
				   (uint32_t)(src1 != 0) << 11;
		case CC_OP_ADDB:
			other = (result - first) & mask;
			return (uint32_t)(result < first) | parity |
				   ((result ^ first ^ other) & 0x10) | zero | negative |
				   sem_sign_to_of((first ^ other ^ ~0u) & (first ^ result),
								  bits);
		case CC_OP_ADCB:
			other = (result - first - carry) & mask;
			return (uint32_t)(carry ? result <= first : result < first) |
				   parity | ((result ^ first ^ other) & 0x10) | zero |
				   negative |
				   sem_sign_to_of((first ^ other ^ ~0u) & (first ^ result),
								  bits);
		case CC_OP_SUBB:
			other = (result + first) & mask;
			return (uint32_t)(other < first) | parity |
				   ((result ^ other ^ first) & 0x10) | zero | negative |
				   sem_sign_to_of((other ^ first) & (other ^ result), bits);
		case CC_OP_SBBB:
			other = (result + first + carry) & mask;
			return (uint32_t)(carry ? other <= first : other < first) | parity |
				   ((result ^ other ^ first) & 0x10) | zero | negative |
				   sem_sign_to_of((other ^ first) & (other ^ result), bits);
		case CC_OP_LOGICB:
			return parity | zero | negative;
		case CC_OP_INCB:
			return first | parity |
				   ((result ^ ((result - 1) & mask) ^ 1) & 0x10) | zero |
				   negative | (uint32_t)(result == sign) << 11;
		case CC_OP_DECB:
			return first | parity |
				   ((result ^ ((result + 1) & mask) ^ 1) & 0x10) | zero |
				   negative | (uint32_t)(result == sign - 1) << 11;
		case CC_OP_SHLB:
			return (first >> (bits - 1) & 1) | parity | zero | negative |
				   sem_sign_to_of(first ^ result, bits);
		case CC_OP_SARB:
			return (first & 1) | parity | zero | negative |
				   sem_sign_to_of(first ^ result, bits);
		case CC_OP_BMILGB:
			return (uint32_t)(first == 0) | zero | negative;
		default:
			return 0;
	}
}

static inline uint32_t sem_sized_carry(unsigned kind, unsigned bits,
									   uint32_t dst, uint32_t src1,
									   uint32_t src2) {
	uint32_t mask = bits == 32 ? ~0u : (1u << bits) - 1;
	uint32_t result = dst & mask, first = src1 & mask, carry = src2 & mask,
			 other = (result + first + carry) & mask;
	switch (kind) {
		case CC_OP_ADDB:
			return result < first;
		case CC_OP_ADCB:
			return carry ? result <= first : result < first;
		case CC_OP_SUBB:
			return ((result + first) & mask) < first;
		case CC_OP_SBBB:
			return carry ? other <= first : other < first;
		case CC_OP_SHLB:
			return first >> (bits - 1) & 1;
		case CC_OP_BMILGB:
			return first == 0;
		default:
			return 0;
	}
}

static inline uint32_t sem_flags_all(uint32_t dst, uint32_t src1, uint32_t src2,
									 uint32_t op) {
	switch (op) {
		case CC_OP_EFLAGS:
			return src1;
		case CC_OP_CLR:
			return 0x44;
		case CC_OP_POPCNT:
			return src1 ? 0 : 0x40;
		case CC_OP_ADCX:
			return (src1 & ~1u) | dst;
		case CC_OP_ADOX:
			return (src1 & ~0x800u) | src2 * 0x800u;
		case CC_OP_ADCOX:
			return (src1 & ~0x801u) | dst | src2 * 0x800u;
		default:
			break;
	}
	if (op < CC_OP_MULB || op > CC_OP_BMILGQ || (op - CC_OP_MULB) % 4 == 3) {
		return 0;
	}
	unsigned size = (op - CC_OP_MULB) % 4;
	return sem_sized_flags(op - size, 8u << size, dst, src1, src2);
}

static inline uint32_t sem_flags_c(uint32_t dst, uint32_t src1, uint32_t src2,
								   uint32_t op) {
	switch (op) {
		case CC_OP_EFLAGS:
		case CC_OP_SARB:
		case CC_OP_SARW:
		case CC_OP_SARL:
		case CC_OP_SARQ:
		case CC_OP_ADOX:
			return src1 & 1;
		case CC_OP_INCB:
		case CC_OP_INCW:
		case CC_OP_INCL:
		case CC_OP_INCQ:
		case CC_OP_DECB:
		case CC_OP_DECW:
		case CC_OP_DECL:
		case CC_OP_DECQ:
			return src1;
		case CC_OP_MULB:
		case CC_OP_MULW:
		case CC_OP_MULL:
		case CC_OP_MULQ:
			return src1 != 0;
		case CC_OP_ADCX:
		case CC_OP_ADCOX:
			return dst;
		default:
			break;
	}
	if (op < CC_OP_MULB || op > CC_OP_BMILGQ || (op - CC_OP_MULB) % 4 == 3) {
		return 0;
	}
	unsigned size = (op - CC_OP_MULB) % 4;
	return sem_sized_carry(op - size, 8u << size, dst, src1, src2);
}

#endif
