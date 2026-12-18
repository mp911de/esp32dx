#include "fast/fast.c"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static u8 ram[16 << 20], expected[sizeof ram];
static unsigned mmio;
static u32 io32(void *opaque, uword address) {
  mmio += 4;
  return 0x84736251u;
}
static u8 io8(void *opaque, uword address) {
  mmio++;
  return (0x84736251u >> (8 * (address & 3)));
}
static u16 io16(void *opaque, uword address) {
  mmio += 2;
  return (0x84736251u >> (8 * (address & 3)));
}

enum Trial {
  ALIGNED,
  UNALIGNED,
  SPLIT,
  MISSING,
  SPLIT_MISSING,
  SEGMENT,
  IO,
  CHANGED
};
typedef struct {
  CPUI386_State registers;
  u32 fault, error, io, next;
} Outcome;
static unsigned retired;

static bool trial(const u8 *image, unsigned length, u32 offset,
                  enum Trial trial, bool installed, Outcome *out) {
  const u32 base = 0x81002000, code = 0x200000, data = 0x44003000;
  memset(ram, 0, sizeof ram);
  CPUI386 *c = cpui386_new(3, (char *)ram, sizeof ram, NULL);
  tiny386_reset(c);
  c->cr0 |= 0x80000001u;
  c->cr3 = 0x100000;
  c->cpl = 0;
  c->code16 = false;
  for (unsigned i = 0; i < 6; i++) {
    c->seg[i].sel = i == SEG_CS ? 8 : 16;
    c->seg[i].base = i == SEG_DS ? 0x1000 : 0;
    c->seg[i].limit = UINT32_MAX;
    c->seg[i].flags = i == SEG_CS ? 0x409b : 0x4093;
    seg_bounds(c, i);
  }
  u32 *pd = (u32 *)(ram + c->cr3), *ct = (u32 *)(ram + 0x101000),
      *dt = (u32 *)(ram + 0x102000);
  pd[base >> 22] = 0x101003;
  pd[data >> 22] = 0x102003;
  for (unsigned i = 0; i < length; i += 4096)
    ct[((base + i) >> 12) & 1023] = (code + i) | 3;
  memcpy(ram + code, image, length);
  u32 addr = data;
  if (trial == UNALIGNED)
    addr += 1;
  if (trial == SPLIT || trial == SPLIT_MISSING)
    addr += 4094;
  dt[(data >> 12) & 1023] = trial == MISSING ? 0
                            : trial == IO    ? 0xa0003
                                             : 0x400003;
  if (trial == SPLIT)
    dt[((data >> 12) + 1) & 1023] = 0x500003;
  for (unsigned i = 0; i < 4096; i++) {
    ram[0x400000 + i] = (u8)(i + 0x21);
    ram[0x500000 + i] = (u8)(i + 0x98);
  }
  if (trial == SEGMENT) {
    c->seg[SEG_DS].limit = addr - 0x1000 + 1;
    seg_bounds(c, SEG_DS);
  }
  u8 modrm = image[offset + 1];
  if (trial == CHANGED)
    ram[code + offset + 1] ^= 8;
  for (unsigned i = 0; i < 8; i++)
    c->gprx[i].r32 = 0x7afca123u * (i + 1);
  c->gprx[modrm & 7].r32 = addr - 0x1000;
  c->cc.mask = 0;
  c->flags = 0xad7;
  c->next_ip = c->ip = base + offset;
  c->cb.iomem_read32 = io32;
  c->cb.iomem_read16 = io16;
  c->cb.iomem_read8 = io8;
  c->ifetch.paddr = 0;
  c->ifetch.laddr = -1;
  tlb_clear(c);
  ftlb_cr0 = -1;
  mmio = 0;
  if (installed) {
    bart_refresh();
    bart_check(c);
  }
  unsigned long long before = le_retired;
  bool ok = installed ? aot_exec(c, 1) : cpu_exec1(c, 1, c->cycle + 1);
  cpui386_get_state(c, &out->registers);
  out->registers.ip = ok ? c->next_ip : c->ip;
  out->fault = ok ? 0 : c->excno;
  out->error = ok ? 0 : c->excerr;
  out->io = mmio;
  out->next = out->registers.ip;
  retired = le_retired - before;
  cpui386_delete(c);
  if (trial == MISSING || trial == SPLIT_MISSING)
    return !ok && out->fault == EX_PF && !out->error &&
           out->registers.cr2 == (trial == MISSING ? data : data + 4096);
  if (trial == SEGMENT)
    return !ok && out->fault == EX_GP && !out->error;
  return ok;
}
int main(int argc, char **argv) {
  if (argc != 2)
    return 1;
  FILE *f = fopen(argv[1], "rb");
  if (!f || fseek(f, 0, SEEK_END))
    return 1;
  long n = ftell(f) - 80;
  if (n < 256 || n > 3 << 20 || fseek(f, 80, SEEK_SET))
    return 1;
  u8 *p = malloc(n);
  if (!p || fread(p, 1, n, f) != (size_t)n)
    return 1;
  fclose(f);
  u32 *h = (u32 *)p;
  if (!bart_le_valid(h, p + 128, n) || !bart_le_records(h, p))
    return 1;
  const u8 *img = p + (h[14] - 0x4a000000u);
  u32 offset = 0;
  for (; offset + 1 < h[4]; offset++) {
    u8 m = img[offset + 1];
    if (img[offset] == 0x8b && m < 64 && (m & 7) != 4 && (m & 7) != 5 &&
        ((m >> 3) & 7) != (m & 7))
      break;
  }
  if (offset + 1 >= h[4])
    return 1;
  const char *names[] = {"aligned",       "unaligned", "split", "missing",
                         "split-missing", "segment",   "mmio",  "changed"};
  for (enum Trial t = ALIGNED; t <= CHANGED; t++) {
    Outcome orig = {0}, active = {0};
    bool a = trial(img, h[4], offset, t, false, &orig);
    memcpy(expected, ram, sizeof ram);
    bool b = trial(img, h[4], offset, t, true, &active);
    bool same = !memcmp(&orig, &active, sizeof orig),
         memory = !memcmp(ram, expected, sizeof ram);
    printf("%s ok=%d/%d matched=%d ram=%d retired=%u fault=%u/%u error=%u/%u "
           "cr2=%08x/%08x io=%u/%u ip=%x/%x\n",
           names[t], a, b, same, memory, retired, orig.fault, active.fault,
           orig.error, active.error, orig.registers.cr2, active.registers.cr2,
           orig.io, active.io, orig.next, active.next);
    if (!a || !b || !same || !memory ||
        retired != (t == ALIGNED || t == UNALIGNED) ||
        orig.io != (t == IO ? 4 : 0))
      return 1;
  }
  return 0;
}
