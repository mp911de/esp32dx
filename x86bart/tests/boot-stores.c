#include <assert.h>
#include <stdio.h>

#include "fast/fast.c"

static const Bart* load_and_activate(const char* file, Candidate* candidate) {
	size_t bytes;
	bart_hold(bart_boot_load(file, &bytes));
	assert(bart && bart->abi == 1);
	candidate->hint = bart->hint;
	bart_active = candidate;
	boot_return = BOOT_NO_RETURN;
	boot_steps = boot_interpreted = 0;
	return bart;
}
static void reset(CPUI386* c, unsigned ip) {
	cpui386_reset(c);
	u32 cs = bart->hint.segs[HINT_ORIGIN];
	for (int i = 0; i < 6; i++) {
		assert(set_seg(c, i, i == SEG_CS ? cs : 0x8000));
	}
	c->flags = 2;
	c->cc.mask = 0;
	c->next_ip = ip;
	c->gprx[4].r16 = 0x1000;
	c->intr = false;
	memset(c->phys_mem, 0, c->phys_mem_size);
	memcpy(c->phys_mem + (cs << 4), bart->image, bart->hi - bart->lo);
	aot_s.rs = cs - bart->hint.segs[0];
	c->cycle = 0;
}
static void assert_same_cpu(CPUI386* a, CPUI386* b) {
	refresh_flags(a);
	refresh_flags(b);
	assert(a->next_ip == b->next_ip && a->flags == b->flags);
	assert(!memcmp(a->gprx, b->gprx, sizeof a->gprx));
	assert(!memcmp(a->seg, b->seg, sizeof a->seg));
	assert(!memcmp(a->phys_mem, b->phys_mem, a->phys_mem_size));
}
int main(int argc, char** argv) {
	assert(argc == 2);
	Candidate candidate = {0};
	load_and_activate(argv[1], &candidate);
	CPUI386* ref = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
	CPUI386* got = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
	u32 cs = bart->hint.segs[HINT_ORIGIN], base = cs << 4, size = bart->hi - bart->lo,
		key = bart->hint.segs[0] << 16;
	u32 ip = 0;
	for (; ip + 5 < size; ip++) {
		const AotEntry *e = aot_search(key | ip),
					   *next = aot_search(key | (ip + 2));
		if (e && next && bart->image[ip] == 0xeb &&
			bart->image[ip + 2] == 0xe9 &&
			bart->range[e->fn].lo == bart->lo + ip &&
			bart->range[e->fn].hi == bart->lo + ip + 2 &&
			bart->range[next->fn].lo == bart->lo + ip + 2) {
			break;
		}
	}
	assert(ip + 5 < size);
	reset(ref, ip);
	reset(got, ip);
	u8 changes[] = {0x40, 0x90};
	memcpy(ref->phys_mem + base + ip, changes, sizeof changes);
	memcpy(got->phys_mem + base + ip, changes, sizeof changes);
	for (int i = 0; i < 3; i++) {
		assert(cpu_exec1(ref, 1, ref->cycle + 1));
		assert(boot_exec(got, 1));
		assert_same_cpu(ref, got);
		assert(bart_active == &candidate && boot_interpreted == (i ? 2 : 1) &&
			   boot_steps == (i == 2));
		if (i < 2) {
			assert(ref->cycle == got->cycle);
		}
	}
	memcpy(ref->phys_mem + base + ip, bart->image + ip, 2);
	memcpy(got->phys_mem + base + ip, bart->image + ip, 2);
	got->next_ip = ref->next_ip = ip;
	assert(cpu_exec1(ref, 1, ref->cycle + 1) && boot_exec(got, 1));
	assert_same_cpu(ref, got);
	assert(boot_interpreted == 2 && boot_steps == 2);
	puts(
		"Changed jump executed INC AX and NOP on x86, resumed the next intact "
		"native jump and accepted restored original bytes.");
	u32 self = 0;
	for (; self + 6 < size; self++) {
		const AotEntry* e = aot_search(key | self);
		if (!e || bart->range[e->fn].lo != bart->lo + self ||
			bart->range[e->fn].hi - bart->lo < ((self + 15) & ~15u) + 2) {
			continue;
		}
		if (!memcmp(bart->image + self, "\xc7\x06\0\0", 4)) {
			break;
		}
	}
	assert(self + 6 < size);
	u32 aligned = (self + 15) & ~15u;
	u32 value = bart_u16(bart->image + self + 4);
	u32 end = bart->range[aot_search(key | self)->fn].hi - bart->lo;
	u32 second = self + 6;
	while (second + 3 <= end && bart->image[second] != 0xa2) {
		second++;
	}
	assert(second + 3 <= end);
	u32 disp = bart_u16(bart->image + second + 1);
	u32 alias = (self + 15 - disp) & ~15u;
	assert(alias + disp >= self && alias + disp < end);
	u32 offsets[] = {0, aligned, alias};
	for (unsigned j = 0; j < 3; j++) {
		reset(got, ip);
		assert(boot_exec(got, 1));
		reset(ref, self);
		reset(got, self);
		u32 dest = offsets[j];
		assert(set_seg(ref, SEG_DS, cs + (dest >> 4)) &&
			   set_seg(got, SEG_DS, cs + (dest >> 4)));
		boot_steps = boot_interpreted = 0;
		unsigned originals = 0;
		do {
			bool last = ref->next_ip == second;
			assert(cpu_exec1(ref, 1, ref->cycle + 1) && boot_exec(got, 1));
			originals++;
			assert_same_cpu(ref, got);
			assert(bart_active == &candidate && !boot_steps &&
				   boot_interpreted == originals && ref->cycle == got->cycle);
			assert(pload16(got, base + dest) == value);
			if (j != 2 || last) {
				break;
			}
			assert(originals < 16 && ref->next_ip >= self &&
				   ref->next_ip < end);
		} while (true);
		if (!j) {
			ref->next_ip = got->next_ip = 0;
			assert(cpu_exec1(ref, 1, ref->cycle + 1) && boot_exec(got, 1));
			assert_same_cpu(ref, got);
			assert(boot_steps == 0 && boot_interpreted == 2 && got->next_ip == 2 &&
				   got->cycle == ref->cycle);
		} else if (j == 2) {
			assert(originals > 1 && got->phys_mem[base + alias + disp] !=
										(u8)bart->image[alias + disp]);
		}
	}
	puts(
		"Original x86 matched each self-store boundary, including the "
		"overwritten entry and two successive writes aliasing distinct "
		"translated blocks.");
	reset(got, ip);
	assert(boot_exec(got, 1));
	boot_interpreted = boot_steps = 0;
	reset(ref, ip);
	reset(got, ip);
	got->phys_mem[base + ip + 1] = ref->phys_mem[base + ip + 1] = 0xfe;
	for (int i = 0; i < 2; i++) {
		assert(cpu_exec1(ref, 1, ref->cycle + 1) && boot_exec(got, 1));
		assert_same_cpu(ref, got);
	}
	assert(boot_exec(got, 1));
	assert(!bart_active && boot_interpreted == 2 && boot_steps == 0);
	puts(
		"Replaced block looping on itself released the module after two "
		"original instructions.");
}
