static u32 le_word(const u8* p) {
	u32 n;
	memcpy(&n, p, 4);
	return n;
}
static u32 le_sign(u32 v, unsigned bits) {
	u32 s = 1u << (bits - 1);
	return (v ^ s) - s;
}
static bool bart_rv_call(const u8* payload, u32 size, u32 pc, u32 regs[32],
						 u8* mem, u32 ram_size) {
	const u32 slot = 0x4a000000, ram = 0x30000000, end = 0xdead0000;
	if (size < 4) {
		return false;
	}
	for (unsigned budget = 0; budget < 8000; budget++) {
		if (pc == end) {
			return true;
		}
		if (pc - slot > size - 4 || (pc & 3)) {
			return false;
		}
		u32 v = le_word(payload + pc - slot), rd = (v >> 7) & 31,
			fn = v >> 12 & 7;
		u32 a = regs[v >> 15 & 31], b = regs[v >> 20 & 31], next = pc + 4;
		u32 imm = le_sign(v >> 20, 12), to = 0;
		switch (v & 127) {
			case 0x37:
				to = v & 0xfffff000u;
				break;
			case 0x17:
				to = pc + (v & 0xfffff000u);
				break;
			case 0x13:
			case 0x33: {
				bool literal = (v & 127) == 0x13;
				u32 arg = literal ? imm : b, hi = v >> 25;
				if ((!literal || fn == 1 || fn == 5) && hi &&
					!(hi == 32 && ((!literal && !fn) || fn == 5))) {
					return false;
				}
				switch (fn) {
					case 0:
						to = !literal && hi ? a - arg : a + arg;
						break;
					case 1:
						to = a << (arg & 31);
						break;
					case 2:
						to = (int32_t)a < (int32_t)arg;
						break;
					case 3:
						to = a < arg;
						break;
					case 4:
						to = a ^ arg;
						break;
					case 5:
						to = hi ? (u32)((int32_t)a >> (arg & 31)) : a >> (arg & 31);
						break;
					case 6:
						to = a | arg;
						break;
					case 7:
						to = a & arg;
						break;
				}
				break;
			}
			case 0x63: {
				bool take;
				switch (fn) {
					case 0:
						take = a == b;
						break;
					case 1:
						take = a != b;
						break;
					case 4:
						take = (int32_t)a < (int32_t)b;
						break;
					case 5:
						take = (int32_t)a >= (int32_t)b;
						break;
					case 6:
						take = a < b;
						break;
					case 7:
						take = a >= b;
						break;
					default:
						return false;
				}
				if (take) {
					next =
						pc + le_sign(((v >> 31) << 12) | ((v >> 7 & 1) << 11) |
										 ((v >> 25 & 63) << 5) |
										 ((v >> 8 & 15) << 1),
									 13);
				}
				rd = 0;
				break;
			}
			case 0x6f:
				to = next;
				next = pc + le_sign(((v >> 31) << 20) | (v & 0xff000u) |
										((v >> 20 & 1) << 11) |
										((v >> 21 & 1023) << 1),
									21);
				break;
			case 0x67:
				if (fn) {
					return false;
				}
				to = next;
				next = (a + imm) & ~1u;
				break;
			case 0x03:
			case 0x23: {
				bool load = (v & 127) == 3;
				if ((load && (fn == 3 || fn > 5)) || (!load && fn > 2)) {
					return false;
				}
				u32 width = 1u << (fn & 3);
				u32 addr =
					a +
					(load ? imm : le_sign(v >> 25 << 5 | (v >> 7 & 31), 12));
				const u8* src = NULL;
				if (addr & (width - 1)) {
					return false;
				}
				if (ram_size >= width && addr - ram <= ram_size - width) {
					if (load) {
						src = mem + (addr - ram);
					} else {
						memcpy(mem + (addr - ram), &b, width);
					}
				} else if (load && addr - slot <= size - width) {
					src = payload + (addr - slot);
				} else {
					return false;
				}
				if (load) {
					memcpy(&to, src, width);
					if (fn < 2) {
						to = le_sign(to, width * 8);
					}
				} else {
					rd = 0;
				}
				break;
			}
			default:
				return false;
		}
		if (rd) {
			regs[rd] = to;
		}
		pc = next;
	}
	return false;
}
static bool le_rv_execute_load(const u8* payload, u32* req, u32* out,
                               u32 target, bool bound, const u8* read) {
	const u32 slot = 0x4a000000, ram = 0x30000000, end = 0xdead0000;
	u32 regs[32] = {0}, mem[32] = {0};
	memcpy(mem, req + 4, 32);
	mem[8] = req[1];
	if (read) {
		mem[9] = ram + 40;
		memcpy(mem + 10, read, 4);
	}
	regs[1] = end;
	regs[2] = ram + sizeof mem;
	regs[10] = ram;
	regs[11] = ram + 32;
	regs[12] = req[0];
	regs[13] = req[1] - req[0];
	regs[14] = req[2];
	regs[15] = req[3];
	regs[16] = target;
	regs[17] = bound;
	if (!bart_rv_call(payload, le_word(payload + 32) - slot,
					  le_word(payload + 24), regs, (u8*)mem, sizeof(mem)) ||
		(read && (mem[9] != ram + 40 || memcmp(mem + 10, read, 4)))) {
		return false;
	}
	out[0] = regs[10];
	out[1] = mem[8];
	memcpy(out + 2, mem, 32);
	return true;
}
static bool le_rv_execute_bound(const u8* payload, u32* req, u32* out,
                                u32 target, bool bound) {
	return le_rv_execute_load(payload, req, out, target, bound, NULL);
}
static bool le_rv_execute(const u8* payload, u32* req, u32* out) {
	return le_rv_execute_bound(payload, req, out, 0, false);
}
