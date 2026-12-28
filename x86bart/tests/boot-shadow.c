#include <assert.h>
#include <stdio.h>

#include "fast/fast.c"

static int irq(void* pic) { return 8; }
static void init(CPUI386* c, unsigned ip, unsigned mask,
				 bool pending) {
	cpui386_reset(c);
	u32 cs = bart->hint.segs[HINT_ORIGIN];
	for (int i = 0; i < 6; i++) {
		assert(set_seg(c, i, i == SEG_CS ? cs : i == SEG_SS ? 0x9f45 : 0));
	}
	c->seg[SEG_SS].flags = mask;
	seg_bounds(c, SEG_SS);
	c->next_ip = ip;
	c->gprx[4].r32 = 0x5bad0105;
	c->flags = 0x46;
	c->cc.mask = 0;
	c->intr = pending;
	memset(c->phys_mem, 0, c->phys_mem_size);
	memcpy(c->phys_mem + (cs << 4), bart->image, bart->hi - bart->lo);
	unsigned v = c->phys_mem[(cs << 4) + ip + 2];
	pstore32(c, 4 * v, 0x70000080u);
	c->phys_mem[0x70080] = 0xcf;
	pstore32(c, 4 * 8, 0x60000090u);
	c->phys_mem[0x60090] = 0xcf;
	c->cb.pic_read_irq = irq;
	c->cycle = 123;
	aot_s.rs = cs - bart->hint.segs[0];
}
static void assert_same_cpu(CPUI386* a, CPUI386* b) {
	refresh_flags(a);
	refresh_flags(b);
	bool ok = !memcmp(a->gprx, b->gprx, sizeof a->gprx) &&
			  !memcmp(a->seg, b->seg, sizeof a->seg) && a->flags == b->flags &&
			  a->ip == b->ip && a->next_ip == b->next_ip &&
			  a->intr == b->intr && a->cr0 == b->cr0 && a->cr2 == b->cr2 &&
			  a->cycle == b->cycle && a->excno == b->excno &&
			  a->excerr == b->excerr &&
			  !memcmp(a->phys_mem, b->phys_mem, a->phys_mem_size);
	if (!ok) {
		fprintf(stderr,
				"mismatch ip %x/%x next %x/%x cs %x/%x sp %x/%x irq %u/%u "
				"flags %x/%x cycle %lu/%lu exc %x/%x RAM %d\n",
				a->ip, b->ip, a->next_ip, b->next_ip, a->seg[SEG_CS].sel,
				b->seg[SEG_CS].sel, a->gprx[4].r16, b->gprx[4].r16, a->intr,
				b->intr, a->flags, b->flags, a->cycle, b->cycle, a->excno,
				b->excno, memcmp(a->phys_mem, b->phys_mem, a->phys_mem_size));
		abort();
	}
}
int main(int argc, char** argv) {
	assert(argc == 2);
	size_t n;
	bart_hold(bart_boot_load(argv[1], &n));
	assert(bart);
	Candidate candidate = {.hint = bart->hint};
	unsigned ip = 0;
	for (; ip + 2 < bart->hi - bart->lo; ip++) {
		const AotEntry* e = aot_search(((u32)bart->hint.segs[0] << 16) | ip);
		if (e && bart->image[ip] == 0xfb && bart->image[ip + 1] == 0xcd &&
			bart->image[ip + 2] != 8 &&
			bart->range[e->fn].lo == bart->lo + ip &&
			bart->range[e->fn].hi == bart->lo + ip + 3) {
			break;
		}
	}
	assert(ip + 2 < bart->hi - bart->lo);
	CPUI386* ref = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
	CPUI386* got = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
	for (unsigned test = 0; test < 8; test++) {
		unsigned mask = (test & 1) ? 0x91 : 0x93,
				 budget = (test & 2) ? 65536 : 1;
		bool pending = test & 4;
		init(ref, ip, mask, pending);
		init(got, ip, mask, pending);
		bart_active = &candidate;
		boot_return = BOOT_NO_RETURN;
		boot_interrupt = false;
		boot_steps = boot_interpreted = 0;
		bool refok = cpu_exec1(ref, 1, ref->cycle + budget);
		bool ok = boot_exec(got, budget);
		assert(refok == ok);
		assert_same_cpu(ref, got);
		assert(boot_steps == 0 && got->intr == pending);
		if (test & 1) {
			assert(!ok && boot_interpreted == 1 && got->excno == EX_SS &&
				   !got->excerr && got->ip == ip + 1 &&
				   got->gprx[4].r16 == 0x105 && (got->flags & IF) &&
				   boot_return == BOOT_NO_RETURN);
		} else {
			assert(ok && boot_interpreted == 2 && !(got->flags & IF) &&
				   got->next_ip == 0x80 &&
				   boot_return == BOOT_SOFTWARE_RETURN);
			u32 frame = got->seg[SEG_SS].base + got->gprx[4].r16;
			assert(pload16(got, frame) == ip + 3 &&
				   pload16(got, frame + 2) == bart->hint.segs[HINT_ORIGIN] &&
				   pload16(got, frame + 4) == 0x246);
			assert(cpu_exec1(ref, 1, ref->cycle + 1) && boot_exec(got, 1));
			assert_same_cpu(ref, got);
			assert(boot_return == BOOT_NO_RETURN &&
				   (got->flags & IF) && got->intr == pending &&
				   got->next_ip == ip + 3);
			if (pending) {
				ref->intr = false;
				ref->ip = ref->next_ip;
				assert(deliver(ref, 8, true));
				cpui386_step(got, 1);
				assert_same_cpu(ref, got);
				assert(!got->intr && got->seg[SEG_CS].sel == 0x6000 &&
					   got->next_ip == 0x90 && pload16(got, frame) == ip + 3);
			}
		}
		printf(
			"SS %02x, budget %u, IRQ %u: %s, %u native and %u original.\n",
			mask, budget, pending,
			ok ? (pending ? "INT, IRET, IRQ0" : "INT, IRET") : "#SS(0) at INT",
			boot_steps, boot_interpreted);
	}
	init(ref, ip, 0x93, true);
	init(got, ip, 0x93, true);
	ref->flags |= IF;
	got->flags |= IF;
	boot_return = BOOT_NO_RETURN;
	boot_steps = boot_interpreted = 0;
	assert(boot_exec(got, 1));
	assert_same_cpu(ref, got);
	ref->intr = false;
	ref->ip = ref->next_ip;
	assert(deliver(ref, 8, true));
	cpui386_step(got, 1);
	assert_same_cpu(ref, got);
	assert(boot_steps == 0 && boot_interpreted == 0 &&
		   pload16(got, got->seg[SEG_SS].base + got->gprx[4].r16) == ip);
	puts("IRQ0 before STI when IF was already set, 0 retired.");
}
