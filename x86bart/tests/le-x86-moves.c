#include "i386.c"
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
_Static_assert(sizeof(CPUI386_State) == 112 &&
                   offsetof(CPUI386_State, ip) == 64,
               "x86 state layout");
int main(void) {
  u8 *mem = calloc(1, 0x200000);
  if (!mem)
    return 1;
  CPUI386 *c = cpui386_new(3, (char *)mem, 0x200000, NULL);
  if (!c)
    return 1;
  cpui386_reset(c);
  c->cr0 |= 1 | 0x80000000u;
  c->cr3 = 0x100000;
  u32 site[4];
  size_t n;
  while ((n = fread(site, 1, sizeof site, stdin)) == sizeof site) {
    u32 base = site[3], ip = base + site[0];
    memset(mem + 0x100000, 0, 8192);
    ((u32 *)(mem + 0x100000))[ip >> 22] = 0x101003;
    ((u32 *)(mem + 0x100000))[(ip + 4) >> 22] = 0x101003;
    ((u32 *)(mem + 0x101000))[(ip >> 12) & 1023] = 0x2003;
    ((u32 *)(mem + 0x101000))[((ip + 4) >> 12) & 1023] =
        ((ip >> 12) == ((ip + 4) >> 12)) ? 0x2003 : 0x3003;
    u8 *pc = mem + 0x2000 + (ip & 4095);
    pc[0] = site[1];
    memcpy(pc + 1, site + 2, 4);
    c->seg[SEG_CS].sel = 8;
    c->seg[SEG_CS].base = 0;
    c->seg[SEG_CS].limit = 0xffffffff;
    c->seg[SEG_CS].flags = 0x409b;
    c->cpl = 0;
    c->code16 = false;
    for (unsigned j = 0; j < 8; j++)
      c->gprx[j].r32 = 0xaaaaffffu * ip + 0xc1c1c1c1u * j;
    u32 operand = 0;
    if (site[1] == 0x8b) {
      u8 m = site[2];
      if (m >= 192) {
        operand = c->gprx[m & 7].r32;
      } else {
        u32 address = 0x44003001u + (ip & 7);
        c->gprx[m & 7].r32 = address - (m >> 6 == 1 ? (s8)(site[2] >> 8) : 0);
        for (unsigned j = 0; j < 2; j++) {
          struct I386Segment *seg = &c->seg[j ? SEG_SS : SEG_DS];
          seg->base = 0;
          seg->limit = UINT32_MAX;
          seg->flags = 0x4093;
        }
        ((u32 *)(mem + 0x100000))[address >> 22] = 0x102003;
        ((u32 *)(mem + 0x102000))[(address >> 12) & 1023] = 0x5003;
        operand = 0x5ca19000u ^ ip;
        memcpy(mem + 0x5000 + (address & 4095), &operand, 4);
      }
    }
    c->flags = 0x202 | (ip & 0x8d5);
    if (site[1] == 0xf5 || site[1] == 0xf8 || site[1] == 0xf9)
      c->flags = (c->flags & ~1u) | site[2];
    if (site[1] == 0x74 || site[1] == 0x75)
      c->flags = (c->flags & ~64u) | ((site[2] >> 8) * 64);
    c->cc.mask = 0;
    c->next_ip = ip;
    c->ip = ip;
    c->ifetch.paddr = 0;
    c->ifetch.laddr = -1;
    tlb_clear(c);
    CPUI386_State before = {0}, after = {0};
    cpui386_get_state(c, &before);
    if (!cpu_exec1(c, 1, c->cycle + 1))
      return 1;
    cpui386_get_state(c, &after);
    after.ip = c->next_ip;
    if (fwrite(site, 12, 1, stdout) != 1 ||
        fwrite(&before, sizeof before, 1, stdout) != 1 ||
        fwrite(&after, sizeof after, 1, stdout) != 1 ||
        (site[1] == 0x8b && fwrite(&operand, sizeof operand, 1, stdout) != 1))
      return 1;
  }
  return n || ferror(stdin);
}
