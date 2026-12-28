static bool le_flat_kernel(CPUI386 *cpu) {
  const struct I386Segment *cs = &cpu->seg[SEG_CS];
  return !cpu->code16 && !cpu->cpl && !(cpu->flags & (VM | TF | 0x10000)) &&
         (cpu->cr0 & 1) && (cs->flags & 0x40fc) == 0x4098 && !(cs->sel & 7) && !cs->base &&
         (cs->limit == 0xffffffffu);
}
static const u8 *le_page(CPUI386 *cpu, u32 address, u32 count) {
  u32 root = cpu->cr3 & ~4095u, off = address & 4095;
  if (!count || count > 4096 - off)
    return NULL;
  if (!(cpu->cr0 & 0x80000000u))
    return bart_ne_ram(cpu, address - off) ? cpu->phys_mem + address : NULL;
  if (!bart_ne_ram(cpu, root))
    return NULL;
  u32 pde = ((u32 *)(cpu->phys_mem + root))[address >> 22], pt = pde & ~4095u;
  if ((pde & 129) != 1 || !bart_ne_ram(cpu, pt))
    return NULL;
  u32 pte = ((u32 *)(cpu->phys_mem + pt))[(address >> 12) & 1023],
      pg = pte & ~4095u;
  if (!(pte & 1) || !bart_ne_ram(cpu, pg))
    return NULL;
  return cpu->phys_mem + pg + off;
}
static bool le_bytes_match(CPUI386 *cpu, u32 address, const u8 *key, unsigned n) {
  while (n) {
    unsigned length = 4096 - (address & 4095u);
    if (length > n)
      length = n;
    const u8 *p = le_page(cpu, address, length);
    if (!p || memcmp(p, key, length))
      return false;
    address += length;
    key += length;
    n -= length;
  }
  return true;
}
static bool le_match(CPUI386 *cpu, const Candidate *c, u32 base) {
  const u8 *h = (const u8 *)&c->hint;
  if (base > 0xffffffffu - (c->hi - c->lo))
    return false;
  for (unsigned i = 0; i < 3; i++) {
    unsigned off = bart_u16(h + 24 + 18 * i);
    if (!le_bytes_match(cpu, base + off, h + 26 + 18 * i, 16))
      return false;
  }
  return true;
}
static bool bart_le_kind(const Candidate *c) {
  return c && c->hint.segs[HINT_MODE] == BART_LE32;
}
typedef enum { SEARCH_TRY, SEARCH_WAITING, SEARCH_RETRY } SearchState;
static SearchState search_state(CPUI386 *cpu, bool missed, u32 until) {
  if (!missed)
    return SEARCH_TRY;
  return (s32)(until - (u32)cpu->cycle) > 0 ? SEARCH_WAITING : SEARCH_RETRY;
}
typedef struct {
  const Candidate *owner;
  u32 page, root, until;
  const u8 *physical;
} LeMiss;
static LeMiss le_misses[32];
static u32 le_bases[32];
static void le_reset(void) {
  memset(le_misses, 0, sizeof le_misses);
  memset(le_bases, 0, sizeof le_bases);
}

static bool le_locate(CPUI386 *cpu, const Candidate *c, unsigned index, u32 ip,
                      const u8 *fetched, u32 *base) {
  unsigned lane = index % 32;
  u32 size = c->hi - c->lo;
  if (ip - le_bases[lane] <= size - 1 && le_match(cpu, c, le_bases[lane])) {
    *base = le_bases[lane];
    return true;
  }
  u32 page = ip >> 12;
  const u8 *frame = fetched - (ip & 4095);
  LeMiss *miss = &le_misses[(index ^ page ^ (page >> 5)) % 32];
  bool missed = miss->owner == c && miss->page == page &&
                miss->root == cpu->cr3 && miss->physical == frame;
  if (search_state(cpu, missed, miss->until) == SEARCH_WAITING)
    return false;
  const u8 *hint = (const u8 *)&c->hint;
  unsigned anchor = bart_u16(hint + 24);
  uint64_t first = (ip >= size - 1 ? ip - (size - 1) : 0u) + (uint64_t)anchor;
  uint64_t last = (uint64_t)ip + anchor;
  if (last > UINT32_MAX - 15)
    last = UINT32_MAX - 15;
  while (first <= last) {
    u32 address = (u32)first;
    unsigned n = 4096 - (address & 4095);
    if (last - first < n)
      n = (unsigned)(last - first) + 1;
    const u8 *p = le_page(cpu, address, n);
    if (p) {
      const u8 *hit = p, *end = p + n;
      while ((hit = memchr(hit, hint[26], (size_t)(end - hit))) != NULL) {
        u32 found = address + (unsigned)(hit - p) - anchor;
        if (le_match(cpu, c, found)) {
          le_bases[lane] = found;
          *base = found;
          return true;
        }
        hit++;
      }
    }
    first += n;
  }
  *miss = (LeMiss){c, page, cpu->cr3, (u32)cpu->cycle + (1u << 23), frame};
  return false;
}

static bool le_page_matches(CPUI386 *cpu, const u32 *h, const u8 *payload,
                            u32 base, u32 ip) {
  u32 page = ip & ~4095u, first = page < base ? 0 : page - base;
  u32 last = first + (page < base ? 4096 - (base - page) : 4096);
  if (last > h[4])
    last = h[4];
  if (first < 4096) {
    for (unsigned i = 0; i < 3; i++) {
      unsigned off = bart_u16(payload + 152 + 18 * i);
      if (off >= first && off + 16 <= last)
        return true;
    }
  }
  const u8 *table = payload + (h[8] - 0x4a000000u),
           *image = payload + (h[14] - 0x4a000000u);
  for (unsigned i = first >> 12; i <= (last - 1) >> 12; i++) {
    unsigned anchor = bart_u16(table + 2 * i), off = i * 4096 + anchor;
    if (anchor <= 4080 && off >= first && off + 16 <= last &&
        le_bytes_match(cpu, base + off, image + off, 16))
      return true;
  }
  return false;
}
#ifdef BUILD_ESP32
extern void *bart_le_load(const char *, size_t *);
#else
#include "le-host.h"
#endif

typedef enum { LE_ABSENT, LE_ACTIVE, LE_RESIDENT, LE_HANDOFF } LeModule;

static LeModule le_module(CPUI386 *cpu, u32 ip, const u8 *fetched,
                          Candidate **owner, u32 *base) {
  if (bart_le_kind(bart_active)) {
    unsigned index = (unsigned)(bart_active - candidates);
    *owner = bart_active;
    if (le_locate(cpu, bart_active, index, ip, fetched, base))
      return LE_ACTIVE;
    if ((u32)cpu->cycle - ne_last_load.cycle < NE_RESIDENCY_CYCLES)
      return LE_RESIDENT;
  }
  for (unsigned i = 0; i < ncandidates; i++) {
    Candidate *c = &candidates[i];
    if (c != bart_active && bart_le_kind(c) && c->state != BART_DISABLED &&
        le_locate(cpu, c, i, ip, fetched, base)) {
      *owner = c;
      return LE_HANDOFF;
    }
  }
  return LE_ABSENT;
}

static bool le_target(CPUI386 *cpu, const u32 *h, const u8 *payload, u32 base,
                      u32 off, u32 imm, u32 *target) {
  if (!h[9])
    return false;
  const u32 *rows = (const u32 *)(payload + (h[10] - 0x4a000000u));
  unsigned lo = 0, hi = h[9];
  while (lo < hi) {
    unsigned mid = lo + (hi - lo) / 2;
    if (rows[22 * mid] < off)
      lo = mid + 1;
    else
      hi = mid;
  }
  if (lo == h[9])
    return false;
  const u32 *r = rows + 22 * lo;
  if (r[0] != off || imm < r[1])
    return false;
  u32 t = imm - r[1];
  if (t > UINT32_MAX - r[2] || !le_page(cpu, imm, 1))
    return false;
  for (unsigned j = 3; j <= 5; j += 2) {
    u32 value = t + r[j + 1];
    if (!le_page_matches(cpu, h, payload, base, base + r[j]) ||
        !le_bytes_match(cpu, base + r[j], (const u8 *)&value, 4))
      return false;
  }
  for (unsigned j = 7; j < 22; j += 5)
    if (!le_bytes_match(cpu, t + r[j], (const u8 *)(r + j + 1), 16))
      return false;
  *target = t;
  return true;
}

static int bart_le_execute(CPUI386 *cpu, u32 ip, const u8 *fetched, const u8 *read) {
  bool carry = *fetched == 0xf5 || *fetched == 0xf8 || *fetched == 0xf9;
  bool branch = *fetched == 0x74 || *fetched == 0x75;
  bool move = *fetched == 0x8b;
  unsigned width = move ? 2 + ((fetched[1] >> 6) == 1) : carry ? 1 : branch ? 2 : 5;
  if (!le_flat_kernel(cpu) || fetched != le_page(cpu, ip, width))
    return BART_NOT_HANDLED;
  u32 base;
  Candidate *c;
  switch (le_module(cpu, ip, fetched, &c, &base)) {
  case LE_ABSENT:
  case LE_RESIDENT:
    return BART_NOT_HANDLED;
  case LE_HANDOFF:
    if (bart_handoff_tried_now(cpu))
      return BART_NOT_HANDLED;
    bart_request_handoff(c);
    return BART_HANDOFF;
  case LE_ACTIVE:
    break;
  }
  u32 limit = c->hi - c->lo;
#ifdef BUILD_ESP32
  const u8 *payload = (const u8 *)bart;
#else
  const u8 *payload = bart_le_buffer + 80;
#endif
  const u32 *h = (const u32 *)payload;
  u32 off = ip - base;
  if ((move && h[1] != 0x10004) || h[4] != limit || limit < width || off > limit - width)
    return BART_NOT_HANDLED;
  if (!le_page_matches(cpu, h, payload, base, ip))
    return BART_NOT_HANDLED;
  u32 imm, regs[10], next = ip;
  regs[9] = (u32)(uintptr_t)read;
  if (carry)
    imm = get_CF(cpu);
  else if (branch)
    imm = fetched[1] | (!!get_ZF(cpu) << 8);
  else if (move)
    imm = fetched[1] | (width == 3 ? (u32)fetched[2] << 8 : 0);
  else
    memcpy(&imm, fetched + 1, 4);
  u32 target = 0;
  bool bound = !carry && !branch && !move && le_target(cpu, h, payload, base, off, imm, &target);
  for (unsigned j = 0; j < 8; j++)
    regs[j] = cpu->gprx[j].r32;
#ifdef BUILD_ESP32
  typedef int (*Entry)(u32 *, u32 *, u32, u32, u8, u32);
  typedef int (*BoundEntry)(u32 *, u32 *, u32, u32, u8, u32, u32, u32);
  unsigned result =
      h[9] ? ((BoundEntry)(uintptr_t)h[6])(regs, &next, base, off, fetched[0],
                                           imm, target, bound)
           : ((Entry)(uintptr_t)h[6])(regs, &next, base, off, fetched[0], imm);
#else
  u32 req[12] = {base, ip, fetched[0], imm}, out[10];
  memcpy(req + 4, regs, 8 * sizeof(u32));
  if (!le_rv_execute_with_read(payload, req, out, target, bound, read))
    abort();
  unsigned result = out[0];
  if (!result)
    return BART_NOT_HANDLED;
  if (carry && result != (*fetched == 0xf9   ? 3
                          : *fetched == 0xf8 ? 2
                                             : 3 - imm))
    abort();
  if (branch && result != 4u + ((*fetched == 0x74) == !!(imm & 256)))
    abort();
  next = out[1];
  unsigned dest = move ? (fetched[1] >> 3) & 7 : (unsigned)(*fetched - 0xb8);
  u32 value = move ? (read ? le_word(read) : regs[fetched[1] & 7]) : imm;
  for (unsigned j = 0; j < 8; j++) {
    if (out[2 + j] != (j == dest ? value : regs[j]))
      abort();
    regs[j] = out[2 + j];
  }
#endif
  if (!result || next != ip + width + (branch && result == 5 ? (s8)fetched[1] : 0) ||
      (carry ? result != 2 && result != 3 : branch ? result != 4 && result != 5 : result != 1))
    return BART_NOT_HANDLED;
  for (unsigned j = 0; j < 8; j++)
    cpu->gprx[j].r32 = regs[j];
  if (carry) {
    cpu->cc.mask &= ~CF;
    SET_BIT(cpu->flags, result == 3, CF);
  }
  insns_native++;
  bart_calls++;
  le_carry_commits += carry;
  le_cross_commits += bound;
  le_retired++;
  return branch && result == 5 ? BART_DONE_BRANCH : BART_DONE;
}
static int bart_le_dispatch(CPUI386 *cpu, u32 ip, const u8 *fetched) {
  return bart_le_execute(cpu, ip, fetched, NULL);
}
