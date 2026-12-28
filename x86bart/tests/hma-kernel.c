#include "fast/fast.c"
#include <assert.h>
#include <stdio.h>
static int irq_count;
static int irq(void *pic) {
  irq_count++;
  return 0x42;
}
static Candidate trial;
static const u32 cs = 0xfdc8, origin_shift = 0xddc8;
static void setup(CPUI386 *cpu, u32 ip) {
  cpui386_reset(cpu);
  for (int i = 0; i < 6; i++)
    assert(set_seg(cpu, i, i == SEG_CS ? cs : 0x1000));
  cpu->next_ip = ip;
  cpu->flags = 2;
  cpu->cc.mask = 0;
  cpu->gprx[4].r16 = 0x8000;
  aot_s.rs = origin_shift;
  bart_active = &trial;
  bart_stage = BART_PLACED;
  bart_watch_lo = AOT_LO + (origin_shift << 4);
  bart_watch_hi = AOT_HI + (origin_shift << 4);
  memcpy(cpu->phys_mem + bart_watch_lo, aot_image, AOT_HI - AOT_LO);
  kernel_allow_interrupts();
  ftlb_flush(cpu);
  tlb_clear(cpu);
}
int main(int argc, char **argv) {
  assert(argc == 2);
  size_t n = 0;
  bart_hold(bart_kernel_load(argv[1], &n));
  assert(bart);
  assert(kernel_acquire());
  u8 *mem = calloc(1, 0x200000);
  CPUI386 *cpu = cpui386_new(3, (char *)mem, 0x200000, NULL);
  setup(cpu, 0x81b7);
  cpu->gprx[6].r16 = 0xfffe;
  u32 pos = (cs << 4) + cpu->next_ip;
  const AotEntry *e = aot_validated_entry(cpu, cs, 0x81b7);
  assert(e);
  aot_import(cpu);
  aot_s.steps = 10000;
  AotState before = aot_s;
  assert(aot_fn[e->fn](&aot_s, e->label) == AOT_INTERP);
  assert(!kernel_memory->count);
  aot_s = before;
  assert(!cpu_exec1(cpu, 1, cpu->cycle + 1) && cpu->excno == EX_GP &&
         cpu->excerr == 0);
  printf("LDS at DS:FFFE falls back to original #GP(0).\n");
  setup(cpu, 0x81b7);
  assert(aot_validated_entry(cpu, cs, 0x81b7));
  mem[pos] ^= 1;
  assert(!aot_validated_entry(cpu, cs, 0x81b7));
  cpu->gprx[6].r16 = 0x100;
  mem[0x10100] = 0x42;
  mem[0x10101] = 0x17;
  assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
  assert(cpu->seg[SEG_ES].sel == 0 && cpu->gprx[6].r16 == 0x1742);
  printf("Changed LDS to LES at an approved site. Original x86 loaded ES.\n");
  setup(cpu, 0x81b7);
  assert(set_seg(cpu, SEG_CS, cs + 1));
  cpu->next_ip -= 16;
  assert(!aot_validated_entry(cpu, cs + 1, cpu->next_ip));
  cpu->gprx[6].r16 = 0x100;
  mem[0x10100] = 0x55;
  mem[0x10101] = 0x17;
  mem[0x10102] = 0x24;
  mem[0x10103] = 0x10;
  assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
  assert(cpu->seg[SEG_DS].sel == 0x1024 && cpu->gprx[6].r16 == 0x1755);
  printf("Physical alias via CS+1:IP-16 ran the original instruction at the "
         "same physical address.\n");
  for (int native = 0; native < 2; native++) {
    setup(cpu, 0x418c);
    cpu->intr = true;
    cpu->cb.pic_read_irq = irq;
    cpu->gprx[3].r16 = 0x7777;
    pstore16(cpu, 0x108, 0x100);
    pstore16(cpu, 0x10a, 0x2000);
    mem[0x20100] = 0xf4;
    if (native) {
      assert(aot_exec_module(cpu, 1));
    } else
      tiny386_step(cpu, 1);
    assert(cpu->flags & IF);
    assert(cpu->intr && cpu->next_ip == 0x418f && cpu->gprx[3].r16 == 0x1000 &&
           kernel_state == KERNEL_INTERRUPTS_ALLOWED);
    tiny386_step(cpu, 1);
    assert(!cpu->intr && cpu->seg[SEG_CS].sel == 0x2000 &&
           pload16(cpu, 0x17ffa) == 0x418f);
  }
  assert(irq_count == 2);
  puts("A pending IRQ before STI was delivered after MOV BX,SS, including when "
       "the slice ended at STI.");
  setup(cpu, 0x9010);
  e = aot_validated_entry(cpu, cs, 0x9010);
  assert(e && e->label >> 12 == 12);
  pos = (cs << 4) + 0x9010;
  cpu->phys_mem[pos + 11] = 0xf9;
  assert(!aot_validated_entry(cpu, cs, 0x9010));
  assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
  refresh_flags(cpu);
  assert(cpu->flags & CF);
  puts("x86 executed STC after changing the last byte of a 12-byte "
       "instruction.");
  setup(cpu, 0x456f);
  cpu->gprx[1].r16 = 37;
  cpu->gprx[6].r16 = 0x200;
  cpu->gprx[7].r16 = 0x300;
  for (unsigned i = 0; i < 37; i++)
    mem[0x10200 + i] = i + 1;
  e = aot_validated_entry(cpu, cs, 0x456f);
  assert(e);
  aot_import(cpu);
  aot_s.steps = 96;
  before = aot_s;
  assert(kernel_step(&aot_s, aot_fn[e->fn], e->label) == KERNEL_REFUSED);
  assert(!memcmp(&before, &aot_s, sizeof(before)) && kernel_memory->count == 2);
  for (unsigned i = 0; i < 37; i++)
    assert(mem[0x10300 + i] == 0);
  assert(cpu_exec1(cpu, 1, cpu->cycle + 1));
  unsigned remaining = cpu->gprx[1].r16;
  assert(remaining && remaining < 37 && cpu->next_ip == 0x456f &&
         cpu->repeating);
  assert(!aot_validated_entry(cpu, cs, 0x456f));
  assert(cpu_exec1(cpu, 1, cpu->cycle + 65536));
  assert(cpu->gprx[1].r16 == 0 && !cpu->repeating && cpu->next_ip == 0x4571 &&
         !memcmp(mem + 0x10200, mem + 0x10300, 37));
  printf("REP MOVSB exhausted native budget after staging two bytes. x86 "
         "copied %u byte before its deadline and resumed the remaining %u.\n",
         37 - remaining, remaining);

  for (unsigned iopl = 0; iopl < 4; iopl++) {
    setup(cpu, 0x418c);
    cpu->cr0 = CR0_PG | 1;
    cpu->cpl = 3;
    cpu->flags = VM | 2 | (iopl << 12);
    cpu->cr3 = 0x2000;
    ((u32 *)(mem + 0x2000))[0] = 0x3027;
    for (unsigned k = 0; k < 512; k++)
      ((u32 *)(mem + 0x3000))[k] = (k << 12) | 0x67;
    tlb_clear(cpu);
    ftlb_flush(cpu);
    if (iopl < 3) {
      assert(!aot_validated_entry(cpu, cs, 0x418c));
      assert(!cpu_exec1(cpu, 1, cpu->cycle + 1) && cpu->excno == EX_GP &&
             !cpu->excerr);
      assert(!(cpu->flags & IF) && cpu->ip == 0x418c);
    } else {
      assert(aot_validated_entry(cpu, cs, 0x418c));
      assert(aot_exec_module(cpu, 1) && (cpu->flags & IF) && cpu->next_ip == 0x418f);
    }
  }
  puts("VM86 STI raised the original GP(0) for IOPL 0,1,2. IOPL 3 executed STI "
       "and its interrupt-shadow follower.");

  setup(cpu, 0x456f);
  assert(aot_validated_entry(cpu, cs, 0x456f));
  cpu->flags |= IF;
  cpu->intr = true;
  u32 start = cpu->next_ip, guest_cycle = cpu->cycle;
  assert(aot_exec_module(cpu, 20) && cpu->next_ip == start &&
         cpu->cycle == guest_cycle);
  cpu->intr = false;
  assert(sizeof(*kernel_memory) == 5128);
  puts("A pending unmasked interrupt returned to the scheduler before the next "
       "instruction. A high-latency memory profile delegated REP to x86.");

  setup(cpu, 0x4144);
  cpu->cr0 = CR0_PG | 1;
  cpu->cpl = 3;
  cpu->flags = VM | 0x3002;
  cpu->cr3 = 0x2000;
  ((u32 *)(mem + 0x2000))[0] = 0x3027;
  for (unsigned k = 0; k < 512; k++)
    ((u32 *)(mem + 0x3000))[k] = (k << 12) | 0x67;
  ((u32 *)(mem + 0x3000))[0x10] = 0x10025;
  tlb_clear(cpu);
  ftlb_flush(cpu);
  cpu->gprx[0].r16 = 0xbeef;
  e = aot_validated_entry(cpu, cs, 0x4144);
  assert(e);
  aot_import(cpu);
  aot_s.steps = 500;
  before = aot_s;
  u16 previous = pload16(cpu, 0x105ec);
  assert(kernel_step(&aot_s, aot_fn[e->fn], e->label) == KERNEL_REFUSED &&
         !memcmp(&before, &aot_s, sizeof(before)));
  assert(pload16(cpu, 0x105ec) == previous);
  assert(!cpu_exec1(cpu, 1, cpu->cycle + 1) && cpu->excno == EX_PF &&
         cpu->excerr == 7 && cpu->cr2 == 0x105ec);
  puts("A VM86 store to a user read-only page left RAM and native state "
       "intact. Original x86 raised PF(7) at the store address.");
  setup(cpu, 0x4157);
  cpu->seg[SEG_FS].base = 0x12590;
  cpu->seg[SEG_FS].flags = 0x92;
  cpu->seg[SEG_ES].limit = 0xffffffff;
  struct I386Segment fs = cpu->seg[SEG_FS], es = cpu->seg[SEG_ES];
  cpu->gprx[0].r32 = 0x7abc1789;
  assert(aot_validated_entry(cpu, cs, 0x4157) && aot_exec_module(cpu, 1));
  assert(cpu->gprx[0].r32 == 0x7abc0000 && cpu->next_ip == 0x4159);
  assert(!memcmp(&fs, &cpu->seg[SEG_FS], sizeof fs) &&
         !memcmp(&es, &cpu->seg[SEG_ES], sizeof es));
  setup(cpu, 0x414b);
  cpu->seg[SEG_ES].limit = 0xffffffff;
  pstore16(cpu, 0x10584, 0x1357);
  assert(aot_validated_entry(cpu, cs, 0x414b) && aot_exec_module(cpu, 1));
  assert(cpu->gprx[0].r16 == 0x1357 && cpu->next_ip == 0x414e);
  setup(cpu, 0x414b);
  cpu->seg[SEG_DS].base = 0x32000;
  seg_bounds(cpu, SEG_DS);
  pstore16(cpu, 0x32584, 0x2468);
  assert(!aot_validated_entry(cpu, cs, 0x414b));
  assert(cpu_exec1(cpu, 1, cpu->cycle + 1) && cpu->gprx[0].r16 == 0x2468);
  setup(cpu, 0x414b);
  cpu->seg[SEG_DS].limit = 0x584;
  seg_bounds(cpu, SEG_DS);
  assert(!aot_validated_entry(cpu, cs, 0x414b));
  assert(!cpu_exec1(cpu, 1, cpu->cycle + 1) && cpu->excno == EX_GP &&
         !cpu->excerr);
  puts("XOR preserved the hidden ES and FS state. MOV AX used DS and delegated "
       "a changed DS base or limit to x86.");
  kernel_release();
  assert(!kernel_active() && !aot_validated_entry(cpu, cs, 0x456f));
}
