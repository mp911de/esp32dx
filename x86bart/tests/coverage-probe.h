enum {
  COV_OWNER_NONE,
  COV_OWNER_SERVICE_1,
  COV_OWNER_SERVICE_2,
  COV_OWNER_WINDOWS
};

static unsigned cov_service, cov_return, cov_cs, cov_sequence, cov_win_count;
static struct {
  enum {
    COV_NO_INSTRUCTION,
    COV_CANCELLABLE,
    COV_CANCELLABLE_WINDOWS
  } state;
  unsigned id;
  u32 cs, ip;
} cov_last[2];
static unsigned cov_hma_start;
static bool cov_reference, cov_windows;
static FILE *cov_file;

static void cov_close(void) {
  fprintf(cov_file, "END %u %u\n", cov_sequence, cov_win_count);
  if (fclose(cov_file))
    abort();
}

static void cov_init(void) {
  const char *path = getenv("BART_COVERAGE_LOG");
  if (!path) {
    fputs("Set BART_COVERAGE_LOG to the host trace path\n", stderr);
    exit(1);
  }
  cov_file = fopen(path, "w");
  if (!cov_file)
    abort();
  if (atexit(cov_close))
    abort();
  cov_reference = getenv("BART_COVERAGE_REFERENCE") != NULL;
  cov_windows = getenv("BART_COVERAGE_WINDOWS") != NULL;
  fprintf(cov_file, "BEGIN %s %s %u %u\n", cov_reference ? "x86" : "native",
          cov_windows ? "windows" : "dos", COV_WINDOWS_SEGMENT, COV_WINDOWS_LIMIT);
}

static const u8 *cov_host_pointer(CPUI386 *cpu, u32 lin) {
  u32 physical = lin;
  if (cpu->cr0 & CR0_PG) {
    u32 root = cpu->cr3 & ~4095u;
    if (root > cpu->phys_mem_size - 4096)
      return NULL;
    u32 pd = ((u32 *)(cpu->phys_mem + root))[lin >> 22];
    if (!(pd & 1) || (pd & 0x80) || (pd & ~4095u) > cpu->phys_mem_size - 4096)
      return NULL;
    u32 pt = ((u32 *)(cpu->phys_mem + (pd & ~4095u)))[(lin >> 12) & 1023];
    if (!(pt & 1))
      return NULL;
    physical = (pt & ~4095u) + (lin & 4095u);
  }
  if (physical >= cpu->phys_mem_size)
    return NULL;
  return cpu->phys_mem + physical;
}

static bool cov_equal(CPUI386 *cpu, u32 lin, const u8 *b, unsigned n) {
  for (unsigned i = 0; i < n; i++) {
    const u8 *p = cov_host_pointer(cpu, lin + i);
    if (!p || *p != b[i])
      return false;
  }
  return true;
}

static int cov_owner(CPUI386 *cpu, u32 ip) {
  const struct I386Segment *cs = &cpu->seg[SEG_CS];
  if (cov_service != COV_OWNER_NONE) {
    const u8 *p = cov_host_pointer(cpu, cs->base + ip);
    if (!p || p < cpu->phys_mem + cov_hma_start ||
        p >= cpu->phys_mem + cov_hma_start + cov_kernel_size ||
        memcmp(cpu->phys_mem + cov_hma_start + cov_kernel_key_ip - cov_origin,
               cov_kernel_key, sizeof(cov_kernel_key)))
      return COV_OWNER_NONE;
    return cov_service;
  }
  if (cov_windows && cov_win_count < COV_WINDOWS_LIMIT && cpu->cpl == 3 &&
      cpu->code16 && (cpu->cr0 & 0x80000001u) == 0x80000001u &&
      !(cpu->flags & VM) && (cs->flags & 0x40f8) == 0xf8 &&
      ip < cov_user_size && ip <= cs->limit) {
    for (unsigned i = 0; i < 3; i++)
      if (!cov_equal(cpu, cs->base + cov_user_offset[i], cov_user_key[i], 16))
        return COV_OWNER_NONE;
    return COV_OWNER_WINDOWS;
  }
  return COV_OWNER_NONE;
}

static void cov_track_service(CPUI386 *cpu, u32 ip, u8 op) {
  u32 base = cpu->seg[SEG_CS].base, cs = cpu->seg[SEG_CS].sel;
  if (cov_service != COV_OWNER_NONE && cs == cov_cs && ip == cov_return) {
    fprintf(cov_file, "ENDSERVICE %u %04x:%04x %04x %d\n", cov_service, cs, ip,
            cpu->gprx[0].r16, !!get_CF(cpu));
    cov_service = COV_OWNER_NONE;
  }
  if (cov_service == COV_OWNER_NONE && op == 0xcd) {
    for (unsigned i = 0; i < 2; i++) {
      if (ip != cov_client_ip[i] || cpu->gprx[0].r16 >> 8 != cov_client_ah[i] ||
          !cov_equal(cpu, base, cov_client[i], ip + 2))
        continue;
      cov_service = COV_OWNER_SERVICE_1 + i;
      cov_return = ip + 2;
      cov_cs = cs;
      if (cpu->phys_mem_size < 0x10fff0)
        abort();
      unsigned matches = 0;
      for (u32 p = 0x100000; p + cov_kernel_size <= 0x10fff0; p++) {
        if (!memcmp(cpu->phys_mem + p + cov_kernel_key_ip - cov_origin,
                    cov_kernel_key, sizeof(cov_kernel_key))) {
          cov_hma_start = p;
          matches++;
        }
      }
      if (matches != 1)
        abort();
      fprintf(cov_file, "HMA %u %x %x\n", i + 1, cov_hma_start,
              cov_kernel_size);
      fprintf(cov_file, "SERVICE %u %04x:%04x\n", cov_service, cs, ip);
    }
  }
}

static int cov_record_instruction(CPUI386 *cpu, u32 ip, u8 fetched, char engine, int slot) {
  if (!cov_file)
    cov_init();
  cov_track_service(cpu, ip, fetched);
  int owner = cov_owner(cpu, ip);
  if (owner == COV_OWNER_NONE)
    return COV_OWNER_NONE;
  u32 lin = cpu->seg[SEG_CS].base + ip;
  const u8 *op = cov_host_pointer(cpu, lin);
  if (!op || *op != fetched)
    abort();
  unsigned id = ++cov_sequence;
  if (owner == COV_OWNER_WINDOWS) {
    cov_win_count++;
    for (unsigned i = 0; i < 2; i++)
      if (cov_last[i].state == COV_CANCELLABLE_WINDOWS)
        cov_last[i].state = COV_CANCELLABLE;
  }
  if (slot >= 0) {
    cov_last[slot].state =
        owner == COV_OWNER_WINDOWS ? COV_CANCELLABLE_WINDOWS : COV_CANCELLABLE;
    cov_last[slot].id = id;
    cov_last[slot].cs = cpu->seg[SEG_CS].sel;
    cov_last[slot].ip = ip;
  }
  fprintf(cov_file, "I %u %u %04x %04x %08x %d %d %d %c ", id, owner,
          cpu->seg[SEG_CS].sel, ip, lin, cpu->cpl, !!(cpu->flags & VM),
          !!(cpu->cr0 & CR0_PG), engine);
  for (unsigned i = 0; i < 15; i++) {
    if (ip + i > cpu->seg[SEG_CS].limit)
      break;
    const u8 *p = cov_host_pointer(cpu, lin + i);
    if (!p)
      break;
    fprintf(cov_file, "%02x", *p);
  }
  fputc('\n', cov_file);
  return owner;
}

static void cov_cancel(int slot, char reason) {
  if (cov_last[slot].state == COV_NO_INSTRUCTION)
    return;
  fprintf(cov_file, "X %u %c\n", cov_last[slot].id, reason);
  if (cov_last[slot].state == COV_CANCELLABLE_WINDOWS)
    cov_win_count--;
  cov_last[slot].state = COV_NO_INSTRUCTION;
}

static void cov_mark_last_native(CPUI386 *cpu, u32 ip) {
  if (cov_last[0].state == COV_NO_INSTRUCTION)
    return;
  if (cov_last[0].cs != cpu->seg[SEG_CS].sel || cov_last[0].ip != ip)
    abort();
  fprintf(cov_file, "N %u\n", cov_last[0].id);
}

static void cov_record_native(CPUI386 *cpu, u32 ip) {
  if (cov_service != COV_OWNER_NONE) {
    const u8 *p = cov_host_pointer(cpu, cpu->seg[SEG_CS].base + ip);
    if (p)
      cov_record_instruction(cpu, ip, *p, 'N', -1);
  }
}
