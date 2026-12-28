#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;
#define SLOT 0x4a000000u
#define SVC 0x60000000u
#define ST 0x20000000u
#define STK 0x28000000u
#define RAM 0x30000000u
#define END 0xdead0000u
#define RAMN 0x200000u

static u32 module[0x300000 / 4], size, st[42], irq;
static u8 *const img = (u8 *)module;
static u8 stk[65536], ram[RAMN], expect[RAMN], seen[RAMN];
static u32 addrs[RAMN], used, input[1 << 21], sites[1 << 20];
static const u32 arg_count[] = {2, 2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 6, 10, 5};
static u32 *requests[200000], nreq, current;
static struct {
  u32 request, addr;
  u8 value;
} updates[50000];
static u32 nupdates, next;
static unsigned long long rv, x86, calls;
static const char *path;
static u32 record;

static _Noreturn void reject(const char *what, u32 detail) {
  fprintf(stderr, "%s call %u: %s (%x)\n", path, record, what, detail);
  exit(1);
}

static u8 *memory(u32 a, u32 n) {
  if (a > RAMN - n)
    reject("guest address", a);
  for (u32 j = 0; j < n; j++)
    if (!seen[a + j])
      reject("unrecorded memory", a + j);
  return ram + a;
}

static u8 *address(u32 a, u32 n, int store) {
  if (a - ST <= sizeof st - n)
    return (u8 *)st + (a - ST);
  if (a - STK <= sizeof stk - n)
    return stk + (a - STK);
  if (a - RAM <= RAMN - n)
    return memory(a - RAM, n);
  if (!store && a - SLOT <= size - n)
    return img + (a - SLOT);
  if (!store && a == ST + 400)
    return (u8 *)&irq;
  reject("address", a);
}

static u32 stack_word(u32 p) {
  u32 val;
  if (p - STK > sizeof stk - 4)
    reject("stack", p);
  memcpy(&val, stk + (p - STK), 4);
  return val;
}

static void service(u32 id, u32 *x) {
  if (x[10] != ST)
    reject("service state", id);
  if (id >= 2 && id <= 10) {
    u32 width = 1u << ((id - 2) % 3);
    u8 *p = memory(x[11], width);
    if (id >= 8)
      memcpy(p, x + 12, width);
    else {
      x[10] = 0;
      memcpy(x + 10, p, width);
    }
    return;
  }
  if (current >= nreq || requests[current][0] != 0x20000000 + id)
    reject("service", id);
  u32 *e = requests[current++];
  for (u32 i = 0; i < arg_count[id] && i < 8; i++) {
    u32 a = i == 7 ? stack_word(x[2]) : x[11 + i];
    if (a != e[3 + i])
      reject("service argument", i);
  }
  if (id == 13)
    for (u32 j = 0; j < 2; j++) {
      u32 p = stack_word(x[2] + 4 * (1 + j));
      if (p - STK > sizeof stk - 4)
        reject("scan result", p);
      memcpy(stk + (p - STK), e + 11 + j, 4);
    }
  while (next < nupdates && updates[next].request == current) {
    ram[updates[next].addr] = updates[next].value;
    next++;
  }
  x[10] = e[1];
  st[38] = e[2];
}

#include "rv32.h"

static void access_event(u32 event, u32 val, u32 df) {
  u32 a = event & 0xffffff, width = event >> 24 & 7, tag = event >> 27;
  if ((tag != 8 && tag != 16) || (width != 1 && width != 2 && width != 4) ||
      a > RAMN - width)
    reject("memory event", event);
  for (u32 i = 0; i < width; i++, a++, val >>= 8) {
    if (!seen[a]) {
      seen[a] = 1;
      addrs[used++] = a;
      ram[a] = tag == 16 ? ~val : val;
    } else if (tag == 8 && expect[a] != (u8)val) {
      u32 *r = nreq ? requests[nreq - 1] : NULL;
      if (!r || r[0] != 0x2000000c || df != 1 ||
          a - (r[5] + r[6]) >= (u64)r[1] * r[8] || nupdates >= 50000)
        reject("inconsistent read", a);
      updates[nupdates].request = nreq;
      updates[nupdates].addr = a;
      updates[nupdates++].value = val;
    }
    expect[a] = val;
  }
}

static void replay(u32 *h) {
  u32 *before = h + 4, *after = h + 44;
  u32 markers = 0, last = 0, veto = 0;
  nreq = current = nupdates = next = 0;
  for (u32 i = 0; i < h[3];) {
    u32 v = input[i++];
    if (v < sizeof sites / sizeof *sites) {
      if (v < module[3] || v >= module[4] || veto)
        reject("guest marker", v);
      if (markers++)
        sites[last]++;
      last = v;
    } else if (v >> 28 == 2) {
      u32 id = v - 0x20000000;
      if (id >= 15 || !arg_count[id] || h[3] - i < 2 + arg_count[id] || nreq >= 200000)
        reject("service event", v);
      requests[nreq++] = input + i - 1;
      if (id < 2 && input[i])
        veto++;
      i += 2 + arg_count[id];
    } else {
      if (i == h[3])
        reject("short memory event", v);
      access_event(v, input[i++], before[29]);
    }
  }
  if (veto > 1 || veto > markers ||
      (!veto && markers != before[28] - after[28] - (after[39] - before[39])))
    reject("step count", markers);
  if (markers && !veto)
    sites[last]++;
  x86 += markers - veto;
  memcpy(st, before, 34 * 4);
  memcpy(st + 36, before + 34, 6 * 4);
  irq = before[31];
  st[31] = ST + 400;
  st[34] = RAM;
  st[35] = 1;
  if (h[0] >= module[5] || h[2] >= 4)
    reject("call header", h[0]);
  u32 pc = module[(module[10] - SLOT) / 4 + h[0]];
  if (pc - SLOT >= size)
    reject("entry", pc);
  if (run(pc, h[1], 10000 + 70 * markers) != h[2])
    reject("return", h[2]);
  if (current != nreq)
    reject("unconsumed services", nreq - current);
  if (st[31] != ST + 400 || st[34] != RAM || st[35] != 1)
    reject("state pointer", st[31]);
  st[31] = irq;
  for (u32 i = 0; i < 40; i++)
    if (st[i < 34 ? i : i + 2] != after[i])
      reject("state", i);
  while (used) {
    u32 a = addrs[--used];
    if (ram[a] != expect[a])
      reject("memory", a);
    seen[a] = 0;
  }
  calls++;
}

static FILE *open_input(const char *name) {
  path = name;
  record = 0;
  FILE *f = fopen(path, "rb");
  if (!f) {
    perror(path);
    exit(1);
  }
  return f;
}

int main(int argc, char **argv) {
  if (argc < 3) {
    fprintf(stderr, "usage: replay MODULE TRACE...\n");
    return 1;
  }
  FILE *f = open_input(argv[1]);
  size = fread(img, 1, sizeof module, f);
  if (size < 256 || fgetc(f) != EOF || ferror(f) || module[0] != 0x54524142 ||
      module[1] != 1 || module[15] != size || module[10] % 4 ||
      module[10] - SLOT > size || module[5] > (size - (module[10] - SLOT)) / 4)
    reject("module header", size);
  fclose(f);
  for (u32 i = 0; i < 15; i++)
    module[16 + i] = SVC + 4 * i;
  for (u32 i = 0; i < 65536; i++)
    if (i % 4 != 3)
      expanded[i] = expand(i);
  for (int i = 2; i < argc; i++) {
    f = open_input(argv[i]);
    u32 h[84];
    size_t n;
    while ((n = fread(h, 1, sizeof h, f))) {
      record++;
      if (n != sizeof h || h[3] >= 2097148 || fread(input, 4, h[3], f) != h[3])
        reject("short or oversized record", n);
      replay(h);
    }
    if (!record || !feof(f) || ferror(f))
      reject("empty or unreadable trace", 0);
    fclose(f);
  }
  const char *output = getenv("BART_SITES");
  if (output) {
    f = fopen(output, "w");
    if (!f) {
      perror(output);
      return 1;
    }
    for (u32 i = 0; i < sizeof sites / sizeof *sites; i++)
      if (sites[i] && fprintf(f, "%x %u\n", i, sites[i]) < 0)
        return 1;
    if (fclose(f))
      return 1;
  }
  printf("%llu %llu %llu\n", rv, x86, calls);
}
