#include "fast/fast.c"
#include <assert.h>
#include <stdio.h>

static void setup(CPUI386 *cpu, unsigned ip, int wait, bool reverse) {
  cpui386_reset(cpu);
  cpui386_boot(cpu, wait, wait);
  u32 cs = bart->hint.segs[1];
  for (int i = 0; i < 6; i++)
    assert(set_seg(cpu, i, i == SEG_CS ? cs : i == SEG_ES ? 0x3000 : 0x2000));
  cpu->flags = reverse ? DF | 2 : 2;
  cpu->cc.mask = 0;
  cpu->next_ip = ip;
  cpu->gprx[1].r32 = 0x5678059f;
  cpu->gprx[6].r32 = 0x12341000;
  cpu->gprx[7].r32 = 0x9abc1000;
  memset(cpu->phys_mem, 0, cpu->phys_mem_size);
  memcpy(cpu->phys_mem + (cs << 4), bart->image, bart->hi - bart->lo);
  for (unsigned j = 0; j < 8192; j++)
    cpu->phys_mem[0x20000 + j] = j * 13 + 7;
  cpu->cycle = 0;
  aot_s.rs = cs - bart->hint.segs[0];
}

int main(int argc, char **argv) {
  assert(argc == 2);
  size_t size;
  bart = bart_boot_load(argv[1], &size);
  assert(bart);
  Candidate candidate = {.hint = bart->hint};
  bart_active = &candidate;
  unsigned ip = 0;
  for (; ip + 1 < bart->hi - bart->lo; ip++) {
    const AotEntry *e = aot_search(((u32)bart->hint.segs[0] << 16) | ip);
    if (e && bart->image[ip] == 0xf3 && bart->image[ip + 1] == 0xa4 &&
        bart->range[e->fn].lo == bart->lo + ip &&
        bart->range[e->fn].hi == bart->lo + ip + 2)
      break;
  }
  assert(ip + 1 < bart->hi - bart->lo);
  CPUI386 *ref = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
  CPUI386 *actual = cpui386_new(3, calloc(1, 0x110000), 0x110000, NULL);
  unsigned slices = 0;
  for (unsigned profile = 0; profile < 4; profile++) {
    int wait = profile & 1;
    bool reverse = profile >= 2;
    setup(ref, ip, wait, reverse);
    setup(actual, ip, wait, reverse);
    boot_steps = boot_original = 0;
    const int budgets[] = {1, 9, 17, 127, 65536};
    for (unsigned j = 0; j < sizeof budgets / sizeof budgets[0]; j++) {
      int budget = budgets[j];
      assert(cpu_exec1(ref, 1, ref->cycle + budget));
      assert(boot_exec(actual, budget));
      refresh_flags(ref);
      refresh_flags(actual);
      assert(!memcmp(ref->gprx, actual->gprx, sizeof ref->gprx) &&
             !memcmp(ref->seg, actual->seg, sizeof ref->seg) &&
             ref->ip == actual->ip && ref->next_ip == actual->next_ip &&
             ref->cycle == actual->cycle && ref->flags == actual->flags &&
             ref->repeating == actual->repeating &&
             !memcmp(ref->phys_mem, actual->phys_mem, ref->phys_mem_size));
      assert(boot_steps + boot_original == !actual->repeating);
      slices++;
    }
    assert(!actual->repeating && actual->next_ip == ip + 2 &&
           boot_steps == !reverse && boot_original == reverse);
  }
  printf("%u REP MOVSB slices matched original registers, restart state, "
         "guest clocks, retirement counts and RAM.\n", slices);
}
