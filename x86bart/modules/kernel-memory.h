typedef enum {
  KERNEL_COLLECTING,
  KERNEL_REFUSED,
  KERNEL_COMMITTED,
  KERNEL_INTERRUPT
} KernelStep;
typedef struct {
  u32 pos[1024];
  u8 val[1024];
  unsigned count;
  KernelStep step;
} KernelWriteLog;
static KernelWriteLog *kernel_memory;
static enum {
  KERNEL_INACTIVE,
  KERNEL_INTERRUPTS_ALLOWED,
  KERNEL_INTERRUPTS_HELD
} kernel_state;
enum { KERNEL_LABEL_SHADOW = 0x800 };

static inline bool kernel_active(void) {
  return kernel_state != KERNEL_INACTIVE;
}
static inline void kernel_allow_interrupts(void) {
  if (kernel_state == KERNEL_INTERRUPTS_HELD)
    kernel_state = KERNEL_INTERRUPTS_ALLOWED;
}

static bool kernel_canonical(CPUI386 *cpu, unsigned i) {
  const struct I386Segment *seg = &cpu->seg[i];
  return seg->base == seg->sel * 16u && seg->limit == 0xffff &&
         (seg->flags == 0x93 || seg->flags == 0xf3);
}

static bool kernel_is_register_only(const u8 *p, unsigned n) {
  unsigned op = p[0];
  if (n == 1)
    return (op >= 0x40 && op <= 0x4f) || (op >= 0x90 && op <= 0x99);
  if (op < 0x40 && (op & 7) <= 5) {
    unsigned form = op & 7;
    if (form < 4)
      return n == 2 && p[1] >= 0xc0;
    return n == (form == 4 ? 2 : 3);
  }
  if (n == 2)
    return (op >= 0x70 && op <= 0x7f) || (op >= 0xb0 && op <= 0xb7) ||
           (op >= 0x84 && op <= 0x8b && p[1] >= 0xc0) || op == 0xeb;
  return n == 3 && ((op >= 0xb8 && op <= 0xbf) || op == 0xe9);
}

static bool kernel_ignores_descriptors(CPUI386 *cpu, const u8 *p, unsigned n) {
  if (!kernel_canonical(cpu, SEG_CS))
    return false;
  if (kernel_is_register_only(p, n))
    return true;
  return n == 3 && p[0] == 0xa1 && kernel_canonical(cpu, SEG_DS) &&
         (p[1] != 0xff || p[2] != 0xff);
}

#ifdef BUILD_ESP32
extern void *bart_arena_tail(size_t size);
static bool kernel_acquire(void) {
  kernel_memory = bart_arena_tail(sizeof(*kernel_memory));
  if (!kernel_memory)
    return false;
  kernel_state = KERNEL_INTERRUPTS_ALLOWED;
  return true;
}
static void kernel_release(void) {
  kernel_memory = NULL;
  kernel_state = KERNEL_INACTIVE;
}
#else
static bool kernel_acquire(void) {
  kernel_memory = calloc(1, sizeof(*kernel_memory));
  if (!kernel_memory)
    return false;
  kernel_state = KERNEL_INTERRUPTS_ALLOWED;
  return true;
}
static void kernel_release(void) {
  free(kernel_memory);
  kernel_memory = NULL;
  kernel_state = KERNEL_INACTIVE;
}
#endif
static bool kernel_map(CPUI386 *cpu, u32 lin, int n, int write, u32 *out) {
  if (lin > 0x10fff0u - n || (lin & 4095) + n > 4096)
    return false;
  for (int i = 0; i < 6; i++) {
    u32 offset = lin - cpu->seg[i].base;
    if (offset <= 65535 && offset + n > 65536)
      return false;
  }
  u32 phys = lin, pg = lin >> 12;
  if (cpu->cr0 & CR0_PG) {
    u32 pd = cpu->cr3 & ~4095u;
    if (pd > cpu->phys_mem_size - 4096 || !direct_page(cpu, pd))
      return false;
    u32 de = pload32(cpu, pd + (lin >> 22) * 4), pt = de & ~4095u;
    if ((de & 0x85) != 5 || pt > cpu->phys_mem_size - 4096 ||
        !direct_page(cpu, pt))
      return false;
    u32 pe = pload32(cpu, pt + (pg & 1023) * 4), frame = pe & ~4095u;
    if ((de & pe & 0x25) != 0x25 ||
        (write && ((de & pe & 2) != 2 || !(pe & 0x40))))
      return false;
    if (write && (frame == pd || frame == pt))
      return false;
    phys = frame | (lin & 4095);
    struct tlb_entry *e = &cpu->tlb.tab[pg % tlb_size];
    if (e->lpgno == pg &&
        (e->xaddr != (frame ^ (pg << 12)) || e->pte_lookup[1][!!write]))
      return false;
    ftlb_check(cpu);
    struct ftlb_entry *f = &ftlb[pg & (FTLB_N - 1)];
    if ((f->rtag == pg || f->wtag == pg) &&
        f->delta != (uintptr_t)cpu->phys_mem + frame - (pg << 12))
      return false;
  }
  if (phys > cpu->phys_mem_size - n || !direct_page(cpu, phys))
    return false;
  *out = phys;
  return true;
}
static u32 kernel_read(AotState *s, u32 lin, int n, int write) {
  CPUI386 *cpu = s->cpu;
  u32 pos, v = 0;
  if (!kernel_map(cpu, lin, n, write, &pos)) {
    kernel_memory->step = KERNEL_REFUSED;
    return 0;
  }
  for (int i = 0; i < n; i++) {
    u32 b = cpu->phys_mem[pos + i];
    for (unsigned j = 0; j < kernel_memory->count; j++)
      if (kernel_memory->pos[j] == pos + i)
        b = kernel_memory->val[j];
    v |= b << (8 * i);
  }
  return v;
}
static void kernel_queue_write(AotState *s, u32 lin, int n, u32 value) {
  u32 pos;
  if (!kernel_map(s->cpu, lin, n, 1, &pos) || kernel_memory->count + n > 1024) {
    kernel_memory->step = KERNEL_REFUSED;
    return;
  }
  for (int i = 0; i < n; i++) {
    unsigned j = kernel_memory->count++;
    kernel_memory->pos[j] = pos + i;
    kernel_memory->val[j] = value >> (8 * i);
  }
}

static KernelStep kernel_step(AotState *s, AotFn *fn, u32 label) {
  AotState before = *s;
  kernel_memory->count = 0;
  kernel_memory->step = KERNEL_COLLECTING;
  u32 ret = fn(s, label);
  CPUI386 *cpu = s->cpu;
  if (s->fault || s->steps != before.steps - 1)
    kernel_memory->step = KERNEL_REFUSED;
  if (kernel_memory->step == KERNEL_COLLECTING && ret == AOT_LEAVE) {
    for (unsigned i = 0; i < kernel_memory->count; i++)
      pstore8(cpu, kernel_memory->pos[i], kernel_memory->val[i]);
    return kernel_memory->step = KERNEL_COMMITTED;
  }
  if (kernel_memory->step == KERNEL_COLLECTING &&
      (ret & ~255u) == AOT_KERNEL_INT && before.vm && label >> 12 == 2 &&
      !kernel_memory->count && s->eip == before.eip + 2) {
    u32 pc = cpu->seg[SEG_CS].base + before.eip;
    if (cpu->phys_mem[pc] == 0xcd && cpu->phys_mem[pc + 1] == (ret & 255))
      return kernel_memory->step = KERNEL_INTERRUPT;
  }
  *s = before;
  return kernel_memory->step = KERNEL_REFUSED;
}

static bool kernel_interrupt(CPUI386 *cpu) {
  const u8 vector =
      cpu->phys_mem[cpu->seg[SEG_CS].base + cpu->next_ip + 1];
  cpu->ip = cpu->next_ip;
  cpu->next_ip += 2;
  COUNT_STEPS(1);
  INT(vector, , );
  return true;
}
