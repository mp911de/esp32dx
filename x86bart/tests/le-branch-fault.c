#include "i386.c"
#include "../modules/le-format.h"
#include "../modules/le-rv32.h"

typedef struct {
  CPUI386_State state;
  u32 fault, error;
} Result;

static bool run(const u8 *payload, u32 offset, bool native, Result *result) {
  const u32 ip = 0x81002ffc, base = ip - offset;
  const u8 *image = payload + (le_word(payload + 56) - 0x4a000000u);
  u8 *mem = calloc(1, 0x200000);
  if (!mem)
    return false;
  CPUI386 *c = cpui386_new(3, (char *)mem, 0x200000, NULL);
  if (!c)
    return false;
  cpui386_reset(c);
  c->cr0 |= 0x80000001u;
  c->cr3 = 0x100000;
  ((u32 *)(mem + c->cr3))[ip >> 22] = 0x101003;
  ((u32 *)(mem + 0x101000))[(ip >> 12) & 1023] = 0x2003;
  c->seg[SEG_CS].sel = 8;
  c->seg[SEG_CS].base = 0;
  c->seg[SEG_CS].limit = UINT32_MAX;
  c->seg[SEG_CS].flags = 0x409b;
  c->cpl = 0;
  c->code16 = false;
  c->flags = 0x202 | (image[offset] == 0x74 ? 64 : 0);
  c->cc.mask = 0;
  c->ip = c->next_ip = ip;
  memcpy(mem + 0x2ffc, image + offset, 2);
  c->ifetch.paddr = 0;
  c->ifetch.laddr = -1;
  tlb_clear(c);
  if (native) {
    u32 req[12] = {base, ip, image[offset], image[offset + 1] | (!!get_ZF(c) << 8)};
    u32 out[10];
    for (unsigned j = 0; j < 8; j++)
      req[4 + j] = c->gprx[j].r32;
    if (!le_rv_execute(payload, req, out) || out[0] != 5)
      return false;
    for (unsigned j = 0; j < 8; j++)
      c->gprx[j].r32 = out[2 + j];
    c->next_ip = out[1];
  } else if (!cpu_exec1(c, 1, c->cycle + 1))
    return false;
  u32 target = ip + 2 + image[offset + 1];
  if (c->next_ip != target || cpu_exec1(c, 1, c->cycle + 1) ||
      c->excno != EX_PF || c->cr2 != target || c->ip != target)
    return false;
  cpui386_get_state(c, &result->state);
  result->fault = c->excno;
  result->error = c->excerr;
  cpui386_delete(c);
  free(mem);
  return true;
}

int main(int argc, char **argv) {
  if (argc != 2)
    return 1;
  FILE *f = fopen(argv[1], "rb");
  if (!f || fseek(f, 0, SEEK_END))
    return 1;
  long size = ftell(f) - 80;
  if (size < 256 || size > 3 << 20 || fseek(f, 80, SEEK_SET))
    return 1;
  u8 *p = malloc(size);
  if (!p || fread(p, 1, size, f) != (size_t)size ||
      !bart_le_valid((const u32 *)p, p + 128, size) ||
      !bart_le_records((const u32 *)p, p))
    return 1;
  fclose(f);
  u32 length = le_word(p + 16), img = le_word(p + 56) - 0x4a000000u;
  for (u32 off = 0; off + 1 < length; off++) {
    u8 op = p[img + off], disp = p[img + off + 1];
    if ((op != 0x74 && op != 0x75) || disp < 2 || disp >= 128)
      continue;
    Result x86 = {0}, rv = {0};
    u32 req[12] = {0, off, op, disp | ((op == 0x74) << 8)}, out[10];
    if (!le_rv_execute(p, req, out))
      return 1;
    if (!out[0])
      continue;
    if (!run(p, off, false, &x86) || !run(p, off, true, &rv) ||
        memcmp(&x86, &rv, sizeof x86))
      return 1;
    printf("branch +%x fetched unmapped %08x, x86/RV32 #PF %u error %u\n",
           off, rv.state.ip, rv.fault, rv.error);
    return 0;
  }
  return 1;
}
