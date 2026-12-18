static bool bart_boot(const Candidate* c) { return c && c->hint.segs[52] == 5; }
static bool boot_wait, boot_interrupt;
static struct {
	u16 cs, ip, ss, sp;
	u32 cycle;
	bool active;
} boot_hw;
static u16 boot_ip, boot_sp, boot_ss;
static unsigned boot_steps, boot_original;
static const AotRange* boot_original_range;
static u32 boot_original_left;

static u32 boot_wait_cycle;
static bool boot_mode(CPUI386* cpu) {
	if (!cpu->code16 || cpu->sp_mask != 0xffff || (cpu->cr0 & 0x80000001u) ||
		(cpu->flags & 0x30100) || cpu->phys_mem_size < 0x100000 ||
		cpu->idt.base || cpu->idt.limit < 1023) {
		return false;
	}
	for (unsigned i = 0; i < 6; i++) {
		if (cpu->seg[i].base != cpu->seg[i].sel * 16 ||
			cpu->seg[i].limit != 0xffff) {
			return false;
		}
	}
	return true;
}
static bool bart_has_boot;
static bool boot_match(const BartHint* h) {
	const u16* p = h->segs;
	u32 start = (u32)p[1] * 16;
	return h->count == 1 && start >= 0x500 && start < 0x7c00 &&
		   (!p[33] ? !(p[34] || p[35]) : p[34] < p[33]) && p[4] >= 0x7c00 &&
		   p[4] <= 0x7e00 - 56 && p[3] == p[4] + 51 &&
		   ((const u8*)&p[5])[51] == 0xea;
}
static bool boot_body(const BartHint* h) {
	const u16* p = h->segs;
	static const u8 zero[32];
	return h->count == 1 && p[1] * 16u >= 0x500 && p[1] * 16u < 0x7c00 &&
		   !(p[3] | p[4]) && p[5] + 5u <= p[6] &&
		   p[6] <= 0x7c00u - p[1] * 16u && !(p[33] | p[34] | p[35]) &&
		   memcmp(p + 36, zero, 32);
}
static bool boot_witness(CPUI386* cpu, const BartHint* h) {
	return boot_body(h) || (boot_match(h) && !memcmp(cpu->phys_mem + h->segs[4],
													 h->segs + 5, 56));
}
static bool bart_boot_jump(CPUI386* cpu, u32 ip, u32 cs, u32 off) {
	if (!bart_has_boot || !boot_mode(cpu)) {
		return false;
	}
	for (unsigned i = 0; i < ncandidates; i++) {
		Candidate* c = &candidates[i];
		const u16* p = c->hint.segs;
		if (!bart_boot(c) || c->disabled || !boot_match(&c->hint) ||
			p[1] != cs || p[2] != off || p[3] != cpu->seg[SEG_CS].base + ip ||
			c->hi - c->lo > 0x7c00 - cs * 16 ||
			memcmp(cpu->phys_mem + p[4], p + 5, 56)) {
			continue;
		}
		handoff = c;
		return true;
	}
	return false;
}
#ifdef BUILD_ESP32
extern void* bart_boot_load(const char*, size_t*);
#else
static void* bart_boot_load(const char* path, size_t* bytes) {
	FILE* f = fopen(path, "rb");
	if (!f) {
		return NULL;
	}
	bool ok = bart_le_auth_kind(f, "5");
	fclose(f);
	return ok ? bart_load(path, bytes) : NULL;
}
#endif
static bool boot_owns(CPUI386* cpu, const Candidate* c) {
	const u16* p = c->hint.segs;
	u32 start = (u32)p[1] * 16;
	return bart && bart->abi == 1 && bart->hint.segs[52] == 5 &&
		   bart->lo == c->lo && bart->hi == c->hi &&
		   bart->hi - bart->lo <=
			   (boot_body(&c->hint) ? 0xa0000u : 0x7c00u) - start &&
		   !memcmp(&bart->hint, &c->hint, sizeof(c->hint)) &&
		   boot_witness(cpu, &bart->hint) && boot_mode(cpu) &&
		   cpu->next_ip == p[2] && cpu->seg[SEG_CS].sel == p[1] &&
		   !memcmp(cpu->phys_mem + start, bart->image, bart->hi - bart->lo);
}
static bool boot_precedes(const Candidate* a, const Candidate* b) {
	return a->boot_generation != b->boot_generation
			   ? a->boot_generation > b->boot_generation
			   : strcmp(a->path, b->path) < 0;
}
static void boot_select(CPUI386* cpu, const Candidate* via) {
	u32 jump = via->hint.segs[3];
	Candidate* previous = NULL;
	bart_drop();
	for (;;) {
		Candidate* next = NULL;
		for (unsigned i = 0; i < ncandidates; i++) {
			Candidate* c = &candidates[i];
			const u16* p = c->hint.segs;
			if (!bart_boot(c) || c->disabled || !boot_witness(cpu, &c->hint) ||
				(!jump &&
				 (p[5] != via->hint.segs[5] || p[6] != via->hint.segs[6] ||
				  memcmp(p + 36, via->hint.segs + 36, 32))) ||
				p[3] != jump || p[1] != cpu->seg[SEG_CS].sel ||
				p[2] != cpu->next_ip ||
				(previous && !boot_precedes(previous, c))) {
				continue;
			}
			if (!next || boot_precedes(c, next)) {
				next = c;
			}
		}
		if (!next) {
			return;
		}
		size_t bytes = 0;
		bart = bart_boot_load(next->path, &bytes);
		if (boot_owns(cpu, next) && bart->generation == next->boot_generation) {
			bart_active = next;
			boot_hw.active = boot_wait = boot_interrupt = false;
			boot_steps = boot_original = 0;
			boot_original_range = NULL;
			aot_s.rs = cpu->seg[SEG_CS].sel - bart->hint.segs[0];
			printf("BART active %s generation=%u mode=DOSBOOT\n", next->path,
				   (unsigned)bart->generation);
			return;
		}
		printf("BART rejected %s\n", next->path);
		bart_drop();
		previous = next;
	}
}
static int boot_one(CPUI386* cpu, int budget) {
	cpu->ifetch.paddr = 0;
	u32 before = insns_interp;
	boot_single_step = true;
	bool ok = cpu_exec1(cpu, 1, (unsigned long)cpu->cycle + budget);
	boot_single_step = false;
	cpu->ifetch.paddr = 0;
	ftlb_check(cpu);
	u32 decoded = insns_interp - before;
	if (decoded && (!ok || cpu->repeating))
		decoded--;
	if (ok && cpu->repeating)
		insns_interp--;
	boot_original += decoded;
	return ok;
}
static int boot_release(CPUI386* cpu) {
	printf("BART DOSBOOT retired=%u original=%u next=%04x:%04x\n", boot_steps,
		   boot_original, (unsigned)cpu->seg[SEG_CS].sel,
		   (unsigned)cpu->next_ip);
	bart_drop();
	return true;
}
static int boot_block_original(CPUI386* cpu, int budget, const AotRange* range) {
	if (!boot_original_range)
		boot_original_left = range->hi - range->lo;
	boot_original_range = range;
	if (!boot_original_left)
		return boot_release(cpu);
	if (cpu->intr && (cpu->flags & IF))
		return true;
	boot_original_left--;
	return boot_one(cpu, budget);
}
static bool boot_direct_store(CPUI386* cpu, const u8* bytes, u32 n, u32 origin, u32 extent) {
	u8 op = bytes[0];
	u32 offset, width = 1u + (op & 1);
	if (n >= 3 && (op == 0xa2 || op == 0xa3)) {
		offset = bart_ne_word(bytes + 1);
	} else if (n >= 4 && (bytes[1] & 0xc7) == 6 &&
			   (op == 0x88 || op == 0x89 || op == 0x8c || op == 0xc6 || op == 0xc7)) {
		offset = bart_ne_word(bytes + 2);
		if (op == 0x8c) width = 2;
	} else {
		return false;
	}
	u32 address = cpu->seg[SEG_DS].base + offset;
	if (!aot_store_overlaps(address, width, origin, extent))
		return false;
	for (u32 i = 0; i < bart->functions; i++) {
		AotRange r = bart->range[i];
		if (aot_store_overlaps(address, width, origin + (r.lo - bart->lo), r.hi - r.lo))
			return true;
	}
	return false;
}
static bool boot_copy_span(CPUI386* cpu, int seg, u32 offset, u32 n, bool write) {
	u32 start = cpu->seg[seg].base + offset;
	return n <= rep_room(cpu, seg, write, offset, 1, 1, 0xffff) &&
		   start < 0xa0000 && n <= 0xa0000 - start && !rom_hole(cpu, start, n);
}
static int boot_movsb(CPUI386* cpu, const AotEntry* e, int budget) {
	if (budget <= 0 || (cpu->intr && (cpu->flags & IF)))
		return true;
	u32 count = lreg16(1), ip = cpu->next_ip;
	int setup = cpu->repeating ? 0 : clk386[0xf3] + clk386[0xa4] - 3;
	int each = cpu->mem_clocks.movs;
	u32 remain = rep_stop(count, budget - setup, each);
	u32 chunk = count - remain;
	if (chunk && ((cpu->flags & DF) ||
				  !boot_copy_span(cpu, SEG_DS, lreg16(6), chunk, false) ||
				  !boot_copy_span(cpu, SEG_ES, lreg16(7), chunk, true)))
		return boot_one(cpu, budget);
	aot_import(cpu);
	aot_s.steps = budget;
	aot_s.r[1] = (aot_s.r[1] & 0xffff0000u) | chunk;
	u32 rc = bart->fn[e->fn](&aot_s, e->label);
	if (rc == AOT_INTERP)
		return boot_one(cpu, budget);
	if (rc == AOT_FAULT) {
		u32 untransferred = aot_s.r[1] & 0xffff;
		aot_s.r[1] += remain;
		aot_export(cpu);
		cpu->ip = ip;
		cpu->ifetch.paddr = 0;
		cpu->cycle += setup + (chunk - untransferred) * each;
		bart_drop();
		return false;
	}
	aot_s.r[1] = (aot_s.r[1] & 0xffff0000u) | remain;
	if (remain)
		aot_s.eip = ip;
	aot_export(cpu);
	cpu->ip = ip;
	cpu->repeating = remain != 0;
	cpu->ifetch.paddr = 0;
	cpu->cycle += setup + chunk * each;
	if (!remain) {
		boot_steps++;
		insns_native++;
	}
	return true;
}
static void boot_hardware_irq(CPUI386* cpu, int vector) {
	if (!bart_boot(bart_active) || !bart || boot_wait || boot_hw.active ||
		!boot_mode(cpu) || (unsigned)vector > 255) {
		return;
	}
	u32 sp = lreg16(4), frame = cpu->seg[SEG_SS].base + sp;
	if (sp > 0xfffa || frame > 0xa0000 - 6 ||
		bart_ne_word(cpu->phys_mem + 4 * vector) != cpu->next_ip ||
		bart_ne_word(cpu->phys_mem + 4 * vector + 2) != cpu->seg[SEG_CS].sel) {
		return;
	}
	u16 ip = bart_ne_word(cpu->phys_mem + frame),
		cs = bart_ne_word(cpu->phys_mem + frame + 2);
	const u16* p = bart->hint.segs;
	u32 extent = cs == p[1] ? bart->hi - bart->lo : p[33];
	if (cs != (u16)(p[0] + aot_s.rs) || ip >= extent ||
		!(bart_ne_word(cpu->phys_mem + frame + 4) & IF) ||
		!aot_search(((u32)p[0] << 16) | ip)) {
		return;
	}
	boot_hw.cs = cs;
	boot_hw.ip = ip;
	boot_hw.ss = cpu->seg[SEG_SS].sel;
	boot_hw.sp = sp;
	boot_hw.cycle = (u32)cpu->cycle;
	boot_hw.active = true;
}
static bool boot_at_return(CPUI386* cpu, u32 ip, u16 cs, u16 target, u16 ss,
						   u16 sp, bool hardware) {
	struct fast_win win;
	u32 frame = cpu->seg[SEG_SS].base + lreg16(4);
	if (!boot_mode(cpu) || cpu->seg[SEG_SS].sel != ss || lreg16(4) != sp ||
		frame > 0xa0000 - 6 || bart_ne_word(cpu->phys_mem + frame) != target ||
		bart_ne_word(cpu->phys_mem + frame + 2) != cs ||
		!fast_window(cpu, ip, &win)) {
		return false;
	}
	return *win.pc == 0xcf ||
		   (!hardware && (*win.pc == 0xca || *win.pc == 0xcb));
}
static bool boot_int_return(CPUI386* cpu, u32 cs, u32 next, u8 vector) {
	u32 st = cpu->seg[SEG_SS].base + lreg16(4), vec = 4u * vector;
	if (lreg16(4) > 65530 || st > 0xa0000u - 6 ||
		bart_ne_word(cpu->phys_mem + st) != (u16)next ||
		bart_ne_word(cpu->phys_mem + st + 2) != cs ||
		bart_ne_word(cpu->phys_mem + vec) != cpu->next_ip ||
		bart_ne_word(cpu->phys_mem + vec + 2) != cpu->seg[SEG_CS].sel) {
		return false;
	}
	boot_interrupt = true;
	boot_wait = cpu->seg[SEG_CS].sel != cs;
	boot_wait_cycle = (u32)cpu->cycle;
	boot_ip = next;
	boot_sp = lreg16(4);
	boot_ss = cpu->seg[SEG_SS].sel;
	return true;
}
static int boot_exec(CPUI386* cpu, int budget) {
	const u32 cs = cpu->seg[SEG_CS].sel, ip = cpu->next_ip,
			  bootcs = (u16)(bart->hint.segs[0] + aot_s.rs);
	const u16* p = bart->hint.segs;
	u32 extent = bootcs == p[1] ? bart->hi - bart->lo : p[33];
	if (boot_hw.active || boot_wait) {
		bool hw = boot_hw.active;
		u32 since = hw ? boot_hw.cycle : boot_wait_cycle;
		u16 target = hw ? boot_hw.ip : boot_ip,
			caller = hw ? boot_hw.cs : bootcs, ss = hw ? boot_hw.ss : boot_ss,
			sp = hw ? boot_hw.sp : boot_sp;
		if ((u32)cpu->cycle - since >= 1048576u) {
			bart_drop();
			return true;
		}
		if (!boot_at_return(cpu, ip, caller, target, ss, sp, hw)) {
			return fast_exec(cpu, 1);
		}
		cpu->ifetch.paddr = 0;
		bool ok = cpu_exec1(cpu, 1, (unsigned long)cpu->cycle + 1);
		cpu->ifetch.paddr = 0;
		ftlb_check(cpu);
		if (ok && cpu->seg[SEG_CS].sel == caller && cpu->next_ip == target &&
			(!hw ||
			 (cpu->seg[SEG_SS].sel == ss && lreg16(4) == (u16)(sp + 6)))) {
			if (hw) {
				boot_hw.active = false;
			} else {
				boot_wait = boot_interrupt = false;
			}
		}
		return ok;
	}
	const AotEntry* e = NULL;
	if (!boot_wait && boot_mode(cpu) && cs == bootcs && ip < extent) {
		if (boot_original_range && ip + bart->lo >= boot_original_range->lo &&
			ip + bart->lo < boot_original_range->hi)
			return boot_block_original(cpu, budget, boot_original_range);
		e = aot_search((bart->hint.segs[0] << 16) | ip);
	}
	boot_wait = false;
	if (e && e->fn < bart->functions) {
		AotRange r = bart->range[e->fn];
		u32 lo = r.lo - bart->lo, n = r.hi - r.lo, pc = cs * 16 + ip;
		if (lo == ip && n && n <= extent - ip) {
			if (memcmp(cpu->phys_mem + pc, bart->image + ip, n) ||
				boot_direct_store(cpu, bart->image + ip, n, cs * 16, extent))
				return boot_block_original(cpu, budget, &bart->range[e->fn]);
			if (n == 3 && bart->image[ip] == 0xfb && bart->image[ip + 1] == 0xcd) {
				if (cpu->intr && (cpu->flags & IF))
					return true;
				if (!boot_one(cpu, budget))
					return false;
				boot_int_return(cpu, cs, ip + n, bart->image[ip + 2]);
				return true;
			}
			if (n == 2 && bart->image[ip] == 0xf3 && bart->image[ip + 1] == 0xa4)
				return boot_movsb(cpu, e, budget);
			aot_import(cpu);
			aot_s.steps = budget;
			u32 extra = aot_s.extra;

			u32 rc = bart->fn[e->fn](&aot_s, e->label);
			u32 delta = (u32)budget - aot_s.steps,
				ni = delta - (aot_s.extra - extra);
			aot_export(cpu);
			cpu->ifetch.paddr = 0;
			ftlb_check(cpu);
			if (rc == AOT_INTERP && !delta && cpu->next_ip == ip && boot_body(&bart->hint))
				return boot_block_original(cpu, budget, &bart->range[e->fn]);
			cpu->cycle += delta;
			if (rc == AOT_FAULT) {
				bart_drop();
				cpu->ip = cpu->next_ip;
				return false;
			}
			if ((rc == AOT_CHAIN || rc == AOT_LEAVE || rc == AOT_STOP) && ni) {
				insns_native += ni;
				boot_steps += ni;
				boot_original_range = NULL;

				u32 copy = p[33], dst = cpu->seg[SEG_CS].base;
				if (cpu->seg[SEG_CS].sel != cs && cs == p[1] && copy &&
					copy <= bart->hi - bart->lo && dst >= 0x500 &&
					dst <= 0xa0000 - copy && boot_mode(cpu) && p[34] < copy &&
					cpu->next_ip == p[34] && p[35] == ip + n - 1 &&
					bart->image[p[35]] == 0xcb &&
					!memcmp(cpu->phys_mem + cs * 16, cpu->phys_mem + dst,
							copy)) {
					printf("BART DOSBOOT copied=%u retired=%u next=%04x:%04x\n",
						   (unsigned)copy, boot_steps,
						   (unsigned)cpu->seg[SEG_CS].sel,
						   (unsigned)cpu->next_ip);
					aot_s.rs = cpu->seg[SEG_CS].sel - p[0];
					return true;
				}
				if (cs != p[1] && p[33] && n >= 5 &&
					bart->image[ip + n - 5] == 0xea) {
					for (unsigned i = 0; i < ncandidates; i++) {
						Candidate* c = &candidates[i];
						const u16* q = c->hint.segs;
						if (!c->disabled && bart_boot(c) &&
							boot_body(&c->hint) &&
							q[1] == cpu->seg[SEG_CS].sel &&
							q[2] == cpu->next_ip && q[5] == ip + n - 5 &&
							q[6] == p[33] && !memcmp(p + 36, q + 36, 32)) {
							handoff = c;
							break;
						}
					}
				}
				if (n >= 2 && bart->image[ip + n - 2] == 0xcd &&
					boot_int_return(cpu, cs, ip + n, bart->image[ip + n - 1])) {
					return true;
				}
				if (cpu->seg[SEG_CS].sel == cs) {
					if (boot_interrupt && cpu->next_ip == boot_ip &&
						lreg16(4) == (u16)(boot_sp + 6) &&
						cpu->seg[SEG_SS].sel == boot_ss) {
						boot_interrupt = false;
					}
					return true;
				}
				u32 st = cpu->seg[SEG_SS].base + lreg16(4);
				if (boot_interrupt && lreg16(4) == boot_sp &&
					st <= 0xa0000u - 6 && cpu->seg[SEG_SS].sel == boot_ss &&
					bart_ne_word(cpu->phys_mem + st) == boot_ip &&
					bart_ne_word(cpu->phys_mem + st + 2) == cs) {
					boot_wait = true;
					boot_wait_cycle = (u32)cpu->cycle;
					return true;
				}
			}
		}
	}
	return boot_release(cpu);
}
