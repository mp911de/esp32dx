static bool bart_is_boot(const Candidate* c) { return c && c->hint.segs[HINT_MODE] == BART_BOOT; }
static bool boot_interrupt;
static struct {
	u16 cs, ip, ss, sp;
	u32 cycle;
} boot_hw;
static enum { BOOT_NO_RETURN, BOOT_SOFTWARE_RETURN, BOOT_HARDWARE_RETURN } boot_return;
static u16 boot_ip, boot_sp, boot_ss;
static unsigned boot_steps, boot_interpreted;
static struct {
	enum { BOOT_TRANSLATED, BOOT_ORIGINAL, BOOT_ORIGINAL_USED_UP } state;
	const AotRange* range;
	u32 left;
} boot_block;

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
static bool boot_is_jump_hint(const BartHint* h) {
	const u16* p = h->segs;
	u32 start = (u32)p[HINT_ORIGIN] * 16;
	return h->count == 1 && start >= 0x500 && start < 0x7c00 &&
		   (!p[HINT_COPIED] ? !(p[HINT_COPY_ENTRY] || p[HINT_COPY_RETURN]) : p[HINT_COPY_ENTRY] < p[HINT_COPIED]) && p[HINT_LOADER] >= 0x7c00 &&
		   p[HINT_LOADER] <= 0x7e00 - 56 && p[HINT_JUMP] == p[HINT_LOADER] + 51 &&
		   ((const u8*)&p[HINT_LOADER_CODE])[51] == 0xea;
}
static bool boot_body(const BartHint* h) {
	const u16* p = h->segs;
	static const u8 zero[32];
	return h->count == 1 && p[HINT_ORIGIN] * 16u >= 0x500 && p[HINT_ORIGIN] * 16u < 0x7c00 &&
		   !(p[HINT_JUMP] | p[HINT_LOADER]) && p[HINT_TRANSFER] + 5u <= p[HINT_TRANSFER_END] &&
		   p[HINT_TRANSFER_END] <= 0x7c00u - p[HINT_ORIGIN] * 16u && !(p[HINT_COPIED] | p[HINT_COPY_ENTRY] | p[HINT_COPY_RETURN]) &&
		   memcmp(p + HINT_PROGRAM, zero, 32);
}
static bool boot_hint_applies(CPUI386* cpu, const BartHint* h) {
	return boot_body(h) || (boot_is_jump_hint(h) && !memcmp(cpu->phys_mem + h->segs[HINT_LOADER],
													 h->segs + HINT_LOADER_CODE, 56));
}
static bool boot_request_handoff(CPUI386* cpu, u32 ip, u32 cs, u32 off) {
	if (!bart_has_boot || !boot_mode(cpu)) {
		return false;
	}
	for (unsigned i = 0; i < ncandidates; i++) {
		Candidate* c = &candidates[i];
		const u16* p = c->hint.segs;
		if (!bart_is_boot(c) || c->state == BART_DISABLED || !boot_is_jump_hint(&c->hint) ||
			p[HINT_ORIGIN] != cs || p[HINT_ENTRY] != off || p[HINT_JUMP] != cpu->seg[SEG_CS].base + ip ||
			c->hi - c->lo > 0x7c00 - cs * 16 ||
			memcmp(cpu->phys_mem + p[HINT_LOADER], p + HINT_LOADER_CODE, 56)) {
			continue;
		}
		bart_request_handoff(c);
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
	bool ok = bart_file_sealed(f, 5);
	fclose(f);
	return ok ? bart_load(path, bytes) : NULL;
}
#endif
static bool boot_owns(CPUI386* cpu, const Candidate* c) {
	const u16* p = c->hint.segs;
	u32 start = (u32)p[HINT_ORIGIN] * 16;
	return bart->abi == 1 && bart->hint.segs[HINT_MODE] == BART_BOOT &&
		   bart->lo == c->lo && bart->hi == c->hi &&
		   bart->hi - bart->lo <=
			   (boot_body(&c->hint) ? 0xa0000u : 0x7c00u) - start &&
		   !memcmp(&bart->hint, &c->hint, sizeof(c->hint)) &&
		   boot_hint_applies(cpu, &bart->hint) && boot_mode(cpu) &&
		   cpu->next_ip == p[HINT_ENTRY] && cpu->seg[SEG_CS].sel == p[HINT_ORIGIN] &&
		   !memcmp(cpu->phys_mem + start, bart->image, bart->hi - bart->lo);
}
static bool boot_precedes(const Candidate* a, const Candidate* b) {
	return a->generation != b->generation
			   ? a->generation > b->generation
			   : strcmp(a->path, b->path) < 0;
}
static void boot_activate(CPUI386* cpu, const Candidate* via) {
	u32 jump = via->hint.segs[HINT_JUMP];
	Candidate* previous = NULL;
	bart_drop();
	for (;;) {
		Candidate* next = NULL;
		for (unsigned i = 0; i < ncandidates; i++) {
			Candidate* c = &candidates[i];
			const u16* p = c->hint.segs;
			if (!bart_is_boot(c) || c->state == BART_DISABLED || !boot_hint_applies(cpu, &c->hint) ||
				(!jump &&
				 (p[HINT_TRANSFER] != via->hint.segs[HINT_TRANSFER] || p[HINT_TRANSFER_END] != via->hint.segs[HINT_TRANSFER_END] ||
				  memcmp(p + HINT_PROGRAM, via->hint.segs + HINT_PROGRAM, 32))) ||
				p[HINT_JUMP] != jump || p[HINT_ORIGIN] != cpu->seg[SEG_CS].sel ||
				p[HINT_ENTRY] != cpu->next_ip ||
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
		if (bart_hold(bart_boot_load(next->path, &bytes)) && boot_owns(cpu, next) && bart->generation == next->generation) {
			bart_active = next;
			boot_return = BOOT_NO_RETURN;
			boot_interrupt = false;
			boot_steps = boot_interpreted = 0;
			boot_block.state = BOOT_TRANSLATED;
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
static int boot_interpret_one(CPUI386* cpu, int budget) {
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
	boot_interpreted += decoded;
	return ok;
}
static int boot_release(CPUI386* cpu) {
	printf("BART DOSBOOT retired=%u original=%u next=%04x:%04x\n", boot_steps,
		   boot_interpreted, (unsigned)cpu->seg[SEG_CS].sel,
		   (unsigned)cpu->next_ip);
	bart_drop();
	return true;
}
static int boot_interpret_block_step(CPUI386* cpu, int budget, const AotRange* range) {
	if (boot_block.state == BOOT_TRANSLATED) {
		boot_block.state = BOOT_ORIGINAL;
		boot_block.left = range->hi - range->lo;
	}
	boot_block.range = range;
	if (boot_block.state == BOOT_ORIGINAL_USED_UP)
		return boot_release(cpu);
	if (cpu->intr && (cpu->flags & IF))
		return true;
	if (!--boot_block.left)
		boot_block.state = BOOT_ORIGINAL_USED_UP;
	return boot_interpret_one(cpu, budget);
}
static bool boot_store_hits_code(CPUI386* cpu, const u8* bytes, u32 n, u32 origin, u32 extent) {
	u8 op = bytes[0];
	u32 offset, width = 1u + (op & 1);
	if (n >= 3 && (op == 0xa2 || op == 0xa3)) {
		offset = bart_u16(bytes + 1);
	} else if (n >= 4 && (bytes[1] & 0xc7) == 6 &&
			   (op == 0x88 || op == 0x89 || op == 0x8c || op == 0xc6 || op == 0xc7)) {
		offset = bart_u16(bytes + 2);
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
static bool boot_span_is_ram(CPUI386* cpu, int seg, u32 offset, u32 n, bool write) {
	u32 start = cpu->seg[seg].base + offset;
	return n <= rep_room(cpu, seg, write, offset, 1, 1, 0xffff) &&
		   start < 0xa0000 && n <= 0xa0000 - start && !rom_hole(cpu, start, n);
}
static int boot_movsb(CPUI386* cpu, const AotEntry* e, int budget) {
	if (budget <= 0 || (cpu->intr && (cpu->flags & IF)))
		return true;
	u32 count = lreg16(1), ip = cpu->next_ip;
	int setup = cpu->repeating ? 0 : REP_LEAD;
	int each = MOVS_STEPS;
	u32 remain = rep_stop(count, budget - setup, each);
	u32 chunk = count - remain;
	if (chunk && ((cpu->flags & DF) ||
				  !boot_span_is_ram(cpu, SEG_DS, lreg16(6), chunk, false) ||
				  !boot_span_is_ram(cpu, SEG_ES, lreg16(7), chunk, true)))
		return boot_interpret_one(cpu, budget);
	aot_import(cpu);
	aot_s.steps = budget;
	aot_s.r[1] = (aot_s.r[1] & 0xffff0000u) | chunk;
	u32 rc = bart->fn[e->fn](&aot_s, e->label);
	if (rc == AOT_INTERP)
		return boot_interpret_one(cpu, budget);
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
	if (!bart_is_boot(bart_active) || boot_return != BOOT_NO_RETURN ||
		!boot_mode(cpu) || (unsigned)vector > 255) {
		return;
	}
	u32 sp = lreg16(4), frame = cpu->seg[SEG_SS].base + sp;
	if (sp > 0xfffa || frame > 0xa0000 - 6 ||
		bart_u16(cpu->phys_mem + 4 * vector) != cpu->next_ip ||
		bart_u16(cpu->phys_mem + 4 * vector + 2) != cpu->seg[SEG_CS].sel) {
		return;
	}
	u16 ip = bart_u16(cpu->phys_mem + frame),
		cs = bart_u16(cpu->phys_mem + frame + 2);
	const u16* p = bart->hint.segs;
	u32 extent = cs == p[HINT_ORIGIN] ? bart->hi - bart->lo : p[HINT_COPIED];
	if (cs != (u16)(p[0] + aot_s.rs) || ip >= extent ||
		!(bart_u16(cpu->phys_mem + frame + 4) & IF) ||
		!aot_search(((u32)p[0] << 16) | ip)) {
		return;
	}
	boot_hw.cs = cs;
	boot_hw.ip = ip;
	boot_hw.ss = cpu->seg[SEG_SS].sel;
	boot_hw.sp = sp;
	boot_hw.cycle = (u32)cpu->cycle;
	boot_return = BOOT_HARDWARE_RETURN;
}
static bool boot_at_return(CPUI386* cpu, u32 ip, u16 cs, u16 target, u16 ss,
						   u16 sp, bool hardware) {
	struct fast_win win;
	u32 frame = cpu->seg[SEG_SS].base + lreg16(4);
	if (!boot_mode(cpu) || cpu->seg[SEG_SS].sel != ss || lreg16(4) != sp ||
		frame > 0xa0000 - 6 || bart_u16(cpu->phys_mem + frame) != target ||
		bart_u16(cpu->phys_mem + frame + 2) != cs ||
		!fast_window(cpu, ip, &win)) {
		return false;
	}
	return *win.pc == 0xcf ||
		   (!hardware && (*win.pc == 0xca || *win.pc == 0xcb));
}
static bool boot_begin_int_wait(CPUI386* cpu, u32 cs, u32 next, u8 vector) {
	u32 st = cpu->seg[SEG_SS].base + lreg16(4), vec = 4u * vector;
	if (lreg16(4) > 65530 || st > 0xa0000u - 6 ||
		bart_u16(cpu->phys_mem + st) != (u16)next ||
		bart_u16(cpu->phys_mem + st + 2) != cs ||
		bart_u16(cpu->phys_mem + vec) != cpu->next_ip ||
		bart_u16(cpu->phys_mem + vec + 2) != cpu->seg[SEG_CS].sel) {
		return false;
	}
	boot_interrupt = true;
	boot_return = cpu->seg[SEG_CS].sel != cs ? BOOT_SOFTWARE_RETURN : BOOT_NO_RETURN;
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
	u32 extent = bootcs == p[HINT_ORIGIN] ? bart->hi - bart->lo : p[HINT_COPIED];
	if (boot_return != BOOT_NO_RETURN) {
		bool hw = boot_return == BOOT_HARDWARE_RETURN;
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
			if (!hw) {
				boot_interrupt = false;
			}
			boot_return = BOOT_NO_RETURN;
		}
		return ok;
	}
	const AotEntry* e = NULL;
	if (boot_mode(cpu) && cs == bootcs && ip < extent) {
		if (boot_block.state != BOOT_TRANSLATED && ip + bart->lo >= boot_block.range->lo &&
			ip + bart->lo < boot_block.range->hi)
			return boot_interpret_block_step(cpu, budget, boot_block.range);
		e = aot_search((bart->hint.segs[0] << 16) | ip);
	}
	if (e && e->fn < bart->functions) {
		AotRange r = bart->range[e->fn];
		u32 lo = r.lo - bart->lo, n = r.hi - r.lo, pc = cs * 16 + ip;
		if (lo == ip && n && !r.more && n <= extent - ip) {
			if (memcmp(cpu->phys_mem + pc, bart->image + ip, n) ||
				boot_store_hits_code(cpu, bart->image + ip, n, cs * 16, extent))
				return boot_interpret_block_step(cpu, budget, &bart->range[e->fn]);
			if (n == 3 && bart->image[ip] == 0xfb && bart->image[ip + 1] == 0xcd) {
				if (cpu->intr && (cpu->flags & IF))
					return true;
				if (!boot_interpret_one(cpu, budget))
					return false;
				boot_begin_int_wait(cpu, cs, ip + n, bart->image[ip + 2]);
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
				return boot_interpret_block_step(cpu, budget, &bart->range[e->fn]);
			cpu->cycle += delta;
			if (rc == AOT_FAULT) {
				bart_drop();
				cpu->ip = cpu->next_ip;
				return false;
			}
			if ((rc == AOT_CHAIN || rc == AOT_LEAVE || rc == AOT_STOP) && ni) {
				insns_native += ni;
				boot_steps += ni;
				boot_block.state = BOOT_TRANSLATED;

				u32 copy = p[HINT_COPIED], dst = cpu->seg[SEG_CS].base;
				if (cpu->seg[SEG_CS].sel != cs && cs == p[HINT_ORIGIN] && copy &&
					copy <= bart->hi - bart->lo && dst >= 0x500 &&
					dst <= 0xa0000 - copy && boot_mode(cpu) && p[HINT_COPY_ENTRY] < copy &&
					cpu->next_ip == p[HINT_COPY_ENTRY] && p[HINT_COPY_RETURN] == ip + n - 1 &&
					bart->image[p[HINT_COPY_RETURN]] == 0xcb &&
					!memcmp(cpu->phys_mem + cs * 16, cpu->phys_mem + dst,
							copy)) {
					printf("BART DOSBOOT copied=%u retired=%u next=%04x:%04x\n",
						   (unsigned)copy, boot_steps,
						   (unsigned)cpu->seg[SEG_CS].sel,
						   (unsigned)cpu->next_ip);
					aot_s.rs = cpu->seg[SEG_CS].sel - p[0];
					return true;
				}
				if (cs != p[HINT_ORIGIN] && p[HINT_COPIED] && n >= 5 &&
					bart->image[ip + n - 5] == 0xea) {
					for (unsigned i = 0; i < ncandidates; i++) {
						Candidate* c = &candidates[i];
						const u16* q = c->hint.segs;
						if (c->state != BART_DISABLED && bart_is_boot(c) &&
							boot_body(&c->hint) &&
							q[HINT_ORIGIN] == cpu->seg[SEG_CS].sel &&
							q[HINT_ENTRY] == cpu->next_ip && q[HINT_TRANSFER] == ip + n - 5 &&
							q[HINT_TRANSFER_END] == p[HINT_COPIED] && !memcmp(p + HINT_PROGRAM, q + HINT_PROGRAM, 32)) {
							bart_request_handoff(c);
							break;
						}
					}
				}
				if (n >= 2 && bart->image[ip + n - 2] == 0xcd &&
					boot_begin_int_wait(cpu, cs, ip + n, bart->image[ip + n - 1])) {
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
					bart_u16(cpu->phys_mem + st) == boot_ip &&
					bart_u16(cpu->phys_mem + st + 2) == cs) {
					boot_return = BOOT_SOFTWARE_RETURN;
					boot_wait_cycle = (u32)cpu->cycle;
					return true;
				}
			}
		}
	}
	return boot_release(cpu);
}
