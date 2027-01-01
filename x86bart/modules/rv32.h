#pragma once
static u32 le_word(const u8* p) {
	u32 n;
	memcpy(&n, p, 4);
	return n;
}
static u32 sign_extend(u32 v, unsigned bits) {
	u32 s = 1u << (bits - 1);
	return (v ^ s) - s;
}
enum {
	RV_BAD, RV_LUI, RV_AUIPC, RV_JAL, RV_JALR,
	RV_BEQ, RV_BNE, RV_BLT, RV_BGE, RV_BLTU, RV_BGEU,
	RV_LB, RV_LH, RV_LW, RV_LBU, RV_LHU, RV_SB, RV_SH, RV_SW,
	RV_ADDI, RV_SLLI, RV_SLTI, RV_SLTIU, RV_XORI, RV_SRLI, RV_SRAI, RV_ORI, RV_ANDI,
	RV_ADD, RV_SUB, RV_SLL, RV_SLT, RV_SLTU, RV_XOR, RV_SRL, RV_SRA, RV_OR, RV_AND,
	RV_MUL, RV_MULH, RV_MULHSU, RV_MULHU, RV_DIV, RV_DIVU, RV_REM, RV_REMU, RV_JT, RV_JVT, RV_CYCLE
};
enum { RV_SLOT = 0x4a000000, RV_RAM = 0x30000000 };
#define RV_END 0xdead0000u
typedef struct {
	u8 op, rd, a, b;
	u8 size, known;
	u32 imm;
	uint16_t charge;
	bool charge_pass;
} RvOp;
typedef struct {
	u32 base, size;
	u8* host;
	bool write;
} RvArea;
typedef struct BartRv {
	const u8* payload;
	u32 size;
	RvOp* ops;
	RvArea area[9 + 2 * 24];
	unsigned areas;
	u32 jvt;
	u32 x[32];
	void* context;
	bool allow_misaligned;
	bool (*call)(struct BartRv*, u32 pc);
	void (*charge)(struct BartRv*, u32 charge);
	u32 (*cycle)(const struct BartRv*);
	bool charge_passed;
	u32 pc;
} BartRv;
unsigned long long bart_rv_retired;

static RvOp rv_wide(u32 v) {
	RvOp o = {0, v >> 7 & 31, v >> 15 & 31, v >> 20 & 31, 4, 1, sign_extend(v >> 20, 12)};
	const u32 fn = v >> 12 & 7, hi = v >> 25;
	switch (v & 127) {
		case 0x37:
		case 0x17:
			o.op = (v & 127) == 0x37 ? RV_LUI : RV_AUIPC;
			o.imm = v & 0xfffff000u;
			break;
		case 0x6f:
			o.op = RV_JAL;
			o.imm = sign_extend(((v >> 31) << 20) | (v & 0xff000u) |
								((v >> 20 & 1) << 11) | ((v >> 21 & 1023) << 1), 21);
			break;
		case 0x67:
			o.op = fn ? RV_BAD : RV_JALR;
			break;
		case 0x63: {
			static const u8 ops[] = {RV_BEQ, RV_BNE, 0, 0, RV_BLT, RV_BGE, RV_BLTU, RV_BGEU};
			o.op = ops[fn];
			o.imm = sign_extend(((v >> 31) << 12) | ((v >> 7 & 1) << 11) |
								((v >> 25 & 63) << 5) | ((v >> 8 & 15) << 1), 13);
			break;
		}
		case 0x03: {
			static const u8 ops[] = {RV_LB, RV_LH, RV_LW, 0, RV_LBU, RV_LHU, 0, 0};
			o.op = ops[fn];
			break;
		}
		case 0x73:
			o.op = fn == 1 && !o.rd && v >> 20 == 0x17 ? RV_JVT : fn == 2 && !o.a && v >> 20 == 0xc00 ? RV_CYCLE : RV_BAD;
			break;
		case 0x23:
			o.op = fn > 2 ? RV_BAD : RV_SB + fn;
			o.imm = sign_extend(v >> 25 << 5 | (v >> 7 & 31), 12);
			break;
		case 0x13: {
			static const u8 ops[] = {RV_ADDI, RV_SLLI, RV_SLTI, RV_SLTIU, RV_XORI, RV_SRLI, RV_ORI, RV_ANDI};
			o.op = ops[fn];
			if (fn == 1 || fn == 5) {
				o.imm = o.b;
				if (hi) {
					o.op = fn == 5 && hi == 32 ? RV_SRAI : RV_BAD;
				}
			}
			break;
		}
		case 0x33: {
			static const u8 ops[] = {RV_ADD, RV_SLL, RV_SLT, RV_SLTU, RV_XOR, RV_SRL, RV_OR, RV_AND};
			o.op = hi == 1 ? RV_MUL + fn : hi == 0 ? ops[fn]
				 : hi == 32 && !fn ? RV_SUB : hi == 32 && fn == 5 ? RV_SRA : RV_BAD;
			break;
		}
	}
	return o;
}
static RvOp rv_narrow(u32 v) {
	const u32 fn = v >> 13 & 7, rd = v >> 7 & 31, r2 = v >> 2 & 31;
	const u8 p1 = 8 + (v >> 7 & 7), p2 = 8 + (v >> 2 & 7);
	const u32 imm = sign_extend((v >> 7 & 32) | r2, 6);
	const u32 word = (v >> 7 & 0x38) | (v >> 4 & 4) | (v << 1 & 0x40);
	const u32 jump = sign_extend((v >> 1 & 0x800) | (v << 2 & 0x400) | (v >> 1 & 0x300) |
								 (v << 1 & 0x80) | (v >> 1 & 0x40) | (v << 3 & 0x20) |
								 (v >> 7 & 0x10) | (v >> 2 & 0xe), 12);
	RvOp o = {0, rd, rd, r2, 2, 1, imm};
	switch ((v & 3) << 3 | fn) {
		case 0:
			o.imm = (v >> 7 & 0x30) | (v >> 1 & 0x3c0) | (v >> 4 & 4) | (v >> 2 & 8);
			o.op = o.imm ? RV_ADDI : RV_BAD;
			o.rd = p2;
			o.a = 2;
			break;
		case 2:
			o = (RvOp){RV_LW, p2, p1, 0, 2, 1, word};
			break;
		case 6:
			o = (RvOp){RV_SW, 0, p1, p2, 2, 1, word};
			break;
		case 8:
			o.op = RV_ADDI;
			break;
		case 9:
		case 13:
			o = (RvOp){RV_JAL, fn == 1, 0, 0, 2, 1, jump};
			break;
		case 10:
			o.op = RV_ADDI;
			o.a = 0;
			break;
		case 11:
			if (rd == 2) {
				o.op = RV_ADDI;
				o.imm = sign_extend((v >> 3 & 0x200) | (v >> 2 & 0x10) | (v << 1 & 0x40) |
									(v << 4 & 0x180) | (v << 3 & 0x20), 10);
			} else {
				o.op = RV_LUI;
				o.imm = imm << 12;
			}
			break;
		case 12: {
			static const u8 ops[] = {RV_SUB, RV_XOR, RV_OR, RV_AND};
			const u32 kind = v >> 10 & 3;
			o.rd = o.a = p1;
			o.b = p2;
			o.op = kind == 0 ? RV_SRLI : kind == 1 ? RV_SRAI : kind == 2 ? RV_ANDI
				 : v & 0x1000 ? RV_BAD : ops[v >> 5 & 3];
			if (kind < 2) {
				o.imm &= 31;
			}
			if (kind == 3 && (v & 0x1000)) {
				const u32 low = v >> 5 & 3, form = v >> 2 & 7;
				if (low == 2) {
					o.op = RV_MUL;
				} else if (low == 3 && form == 0) {
					o.op = RV_ANDI;
					o.imm = 255;
				} else if (low == 3 && form == 5) {
					o.op = RV_XORI;
					o.imm = ~0u;
				}
			}
			break;
		}
		case 4: {
			const u32 form = v >> 10 & 7, b1 = v >> 5 & 1, b0 = v >> 6 & 1;
			if (form == 0) {
				o = (RvOp){RV_LBU, p2, p1, 0, 2, 1, b1 << 1 | b0};
			} else if (form == 1) {
				o = (RvOp){b0 ? RV_LH : RV_LHU, p2, p1, 0, 2, 1, b1 << 1};
			} else if (form == 2) {
				o = (RvOp){RV_SB, 0, p1, p2, 2, 1, b1 << 1 | b0};
			} else if (form == 3 && !b0) {
				o = (RvOp){RV_SH, 0, p1, p2, 2, 1, b1 << 1};
			} else {
				o.op = RV_BAD;
			}
			break;
		}
		case 21:
			if ((v >> 10 & 7) == 0) {
				const u32 index = v >> 2 & 255;
				o = (RvOp){RV_JT, index >= 32, 0, 0, 2, 1, index * 4};
			}
			break;
		case 14:
		case 15:
			o = (RvOp){fn == 6 ? RV_BEQ : RV_BNE, 0, p1, 0, 2, 1,
					   sign_extend((v >> 4 & 0x100) | (v << 1 & 0xc0) | (v << 3 & 0x20) |
								   (v >> 7 & 0x18) | (v >> 2 & 6), 9)};
			break;
		case 16:
			o.op = RV_SLLI;
			o.imm &= 31;
			break;
		case 18:
			o.op = RV_LW;
			o.a = 2;
			o.imm = (v >> 7 & 32) | (v >> 2 & 0x1c) | (v << 4 & 0xc0);
			break;
		case 20:
			if (r2) {
				o.op = RV_ADD;
				o.a = v & 0x1000 ? rd : 0;
			} else if (rd) {
				o = (RvOp){RV_JALR, v >> 12 & 1, rd, 0, 2, 1, 0};
			}
			break;
		case 22:
			o = (RvOp){RV_SW, 0, 2, r2, 2, 1, (v >> 7 & 0x3c) | (v >> 1 & 0xc0)};
			break;
	}
	return o;
}
static u8* rv_at(BartRv* m, u32 address, u32 width, bool write) {
	if (!m->allow_misaligned && (address & (width - 1))) {
		return NULL;
	}
	for (unsigned i = 0; i < m->areas; i++) {
		const RvArea* r = &m->area[i];
		if (r->size >= width && address - r->base <= r->size - width) {
			return write && !r->write ? NULL : r->host + (address - r->base);
		}
	}
	if (!write && address - RV_SLOT <= m->size - width) {
		return (u8*)m->payload + (address - RV_SLOT);
	}
	return NULL;
}
static bool bart_rv_run(BartRv* m, u32 pc, unsigned budget) {
	u32* x = m->x;
	unsigned done = 0;
	bool ended = false, charge_passed = m->charge_passed;
	while (done < budget) {
		m->pc = pc;
		const u32 at = pc - RV_SLOT;
		if (at > m->size - 2 || (pc & 1)) {
			if (pc == RV_END) {
				ended = true;
				break;
			}
			if (!m->call || !m->call(m, pc)) {
				break;
			}
			pc = x[1];
			charge_passed = false;
			continue;
		}
		RvOp now = {0}, *o = m->ops ? &m->ops[at >> 1] : &now;
		if (!m->ops || !o->known) {
			const RvOp old = *o;
			uint16_t low;
			memcpy(&low, m->payload + at, 2);
			if ((low & 3) != 3) {
				*o = rv_narrow(low);
			} else if (at <= m->size - 4) {
				*o = rv_wide(le_word(m->payload + at));
			} else {
				break;
			}
			o->charge = old.charge;
			o->charge_pass = old.charge_pass;
		}
		if (o->charge && !charge_passed) m->charge(m, o->charge);
		charge_passed = o->charge_pass;
		const u32 a = x[o->a], b = x[o->b], imm = o->imm;
		u32 to = 0, next = pc + o->size;
		u8 rd = o->rd;
		done++;
		switch (o->op) {
			case RV_LUI: to = imm; break;
			case RV_AUIPC: to = pc + imm; break;
			case RV_JAL: to = next; next = pc + imm; break;
			case RV_JT: {
				const u8* p = rv_at(m, m->jvt + imm, 4, false);
				if (!p) goto out;
				to = next;
				memcpy(&next, p, 4);
				break;
			}
			case RV_JALR: to = next; next = (a + imm) & ~1u; break;
			case RV_BEQ: rd = 0; if (a == b) next = pc + imm; break;
			case RV_BNE: rd = 0; if (a != b) next = pc + imm; break;
			case RV_BLT: rd = 0; if ((int32_t)a < (int32_t)b) next = pc + imm; break;
			case RV_BGE: rd = 0; if ((int32_t)a >= (int32_t)b) next = pc + imm; break;
			case RV_BLTU: rd = 0; if (a < b) next = pc + imm; break;
			case RV_BGEU: rd = 0; if (a >= b) next = pc + imm; break;
			case RV_LB:
			case RV_LBU: {
				const u8* p = rv_at(m, a + imm, 1, false);
				if (!p) goto out;
				to = o->op == RV_LB ? sign_extend(*p, 8) : *p;
				break;
			}
			case RV_LH:
			case RV_LHU: {
				const u8* p = rv_at(m, a + imm, 2, false);
				if (!p) goto out;
				memcpy(&to, p, 2);
				if (o->op == RV_LH) to = sign_extend(to, 16);
				break;
			}
			case RV_LW: {
				const u8* p = rv_at(m, a + imm, 4, false);
				if (!p) goto out;
				memcpy(&to, p, 4);
				break;
			}
			case RV_CYCLE: if (!m->cycle) goto out; to = m->cycle(m); break;
			case RV_JVT: rd = 0; if (a & 63) goto out; m->jvt = a; break;
			case RV_SB:
			case RV_SH:
			case RV_SW: {
				const u32 width = 1u << (o->op - RV_SB);
				u8* p = rv_at(m, a + imm, width, true);
				if (!p) goto out;
				memcpy(p, &b, width);
				rd = 0;
				break;
			}
			case RV_ADDI: to = a + imm; break;
			case RV_SLLI: to = a << imm; break;
			case RV_SLTI: to = (int32_t)a < (int32_t)imm; break;
			case RV_SLTIU: to = a < imm; break;
			case RV_XORI: to = a ^ imm; break;
			case RV_SRLI: to = a >> imm; break;
			case RV_SRAI: to = (u32)((int32_t)a >> imm); break;
			case RV_ORI: to = a | imm; break;
			case RV_ANDI: to = a & imm; break;
			case RV_ADD: to = a + b; break;
			case RV_SUB: to = a - b; break;
			case RV_SLL: to = a << (b & 31); break;
			case RV_SLT: to = (int32_t)a < (int32_t)b; break;
			case RV_SLTU: to = a < b; break;
			case RV_XOR: to = a ^ b; break;
			case RV_SRL: to = a >> (b & 31); break;
			case RV_SRA: to = (u32)((int32_t)a >> (b & 31)); break;
			case RV_OR: to = a | b; break;
			case RV_AND: to = a & b; break;
			case RV_MUL: to = a * b; break;
			case RV_MULH: to = (u32)((int64_t)(int32_t)a * (int32_t)b >> 32); break;
			case RV_MULHSU: to = (u32)((int64_t)(int32_t)a * (int64_t)(uint64_t)b >> 32); break;
			case RV_MULHU: to = (u32)((uint64_t)a * b >> 32); break;
			case RV_DIV: to = !b ? ~0u : (u32)((int64_t)(int32_t)a / (int32_t)b); break;
			case RV_DIVU: to = !b ? ~0u : a / b; break;
			case RV_REM: to = !b ? a : (u32)((int64_t)(int32_t)a % (int32_t)b); break;
			case RV_REMU: to = !b ? a : a % b; break;
			default: goto out;
		}
		if (rd) {
			x[rd] = to;
		}
		pc = next;
	}
out:
	m->pc = pc;
	m->charge_passed = charge_passed;
	bart_rv_retired += done;
	return ended;
}
static bool bart_rv_call(const u8* payload, u32 size, u32 pc, u32 regs[32],
						 u8* mem, u32 ram_size) {
	if (size < 4) {
		return false;
	}
	BartRv m = {.payload = payload, .size = size,
				.area = {{RV_RAM, ram_size, mem, true}}, .areas = 1};
	memcpy(m.x, regs, sizeof(m.x));
	const bool ok = bart_rv_run(&m, pc, 8000);
	memcpy(regs, m.x, sizeof(m.x));
	return ok;
}
