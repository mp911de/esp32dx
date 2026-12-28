#undef NATIVE_POPF
#define NATIVE_POPF(nx)                                                        \
  do {                                                                         \
    u32 v = LD16(ss_base + (esp & 65535u));                                    \
    if (s->vm)                                                                 \
      v = (v & ~0x3000u) | (s->eflags & 0x3000u);                              \
    SETFLAGS(v);                                                               \
    SET16(esp, esp + 2);                                                       \
    COUNT(1);                                                                  \
  } while (0)
#undef NATIVE_IRET
#define NATIVE_IRET(ip)                                                        \
  do {                                                                         \
    u32 off = LD16(ss_base + (esp & 65535u)),                                  \
        cs = LD16(ss_base + ((esp + 2) & 65535u)),                             \
        v = LD16(ss_base + ((esp + 4) & 65535u));                              \
    if (s->vm)                                                                 \
      v = (v & ~0x3000u) | (s->eflags & 0x3000u);                              \
    SET16(esp, esp + 6);                                                       \
    SETFLAGS(v);                                                               \
    s->sel[1] = cs;                                                            \
    cs_base = cs << 4;                                                         \
    eip = off;                                                                 \
    COUNT(1);                                                                  \
    LEAVE();                                                                   \
  } while (0)
#undef NATIVE_INT
#define NATIVE_INT(no, at, nx)                                                 \
  do {                                                                         \
    if (s->vm) {                                                               \
      COUNT(1);                                                                \
      eip = nx;                                                                \
      ret = AOT_KERNEL_INT | (no);                                             \
      goto out;                                                                \
    }                                                                          \
    if (!s->idt0)                                                              \
      INTERP(at);                                                              \
    u32 v = LD32((no) * 4), fl = cc_all(cc_dst, cc_src, cc_src2, cc_op) |      \
                                 (s->df & 0x400) | s->eflags;                  \
    ST16(ss_base + ((esp - 2) & 65535u), fl);                                  \
    ST16(ss_base + ((esp - 4) & 65535u), s->sel[1]);                           \
    ST16(ss_base + ((esp - 6) & 65535u), nx);                                  \
    SET16(esp, esp - 6);                                                       \
    s->sel[1] = v >> 16;                                                       \
    cs_base = s->sel[1] << 4;                                                  \
    s->eflags &= ~0x300u;                                                      \
    eip = v & 65535u;                                                          \
    COUNT(1);                                                                  \
    LEAVE();                                                                   \
  } while (0)
#define TXREAD(n, a) ((n) == 1 ? LD8(a) : (n) == 2 ? LD16(a) : LD32(a))
#define TXWRITE(n, a, v)                                                       \
  do {                                                                         \
    if ((n) == 1)                                                              \
      ST8(a, v);                                                               \
    else if ((n) == 2)                                                         \
      ST16(a, v);                                                              \
    else                                                                       \
      ST32(a, v);                                                              \
  } while (0)
#define RUN_REP_STRING(kind, z, seg, e, ip)                                       \
  do {                                                                         \
    u32 count = lo16(ecx), mask = (z) == 1 ? 255u : (z) == 2 ? 65535u : ~0u;   \
    u32 room = ((u32)steps > 32u ? ((u32)steps - 32u) / 32u : 0u), used = 0;   \
    COUNT(1);                                                                  \
    while (count--) {                                                          \
      if (++used > 1024 || used > room)                                        \
        INTERP(ip);                                                            \
      u32 a = eax & mask, b = 0;                                               \
      if ((kind) == 0xa4 || (kind) == 0xa6 || (kind) == 0xac) {                \
        a = TXREAD(z, (seg) + lo16(esi));                                      \
        SET16(esi, esi + s->df * (z));                                         \
      }                                                                        \
      if ((kind) == 0xa6 || (kind) == 0xae)                                    \
        b = TXREAD(z, es_base + lo16(edi));                                    \
      if ((kind) == 0xa4 || (kind) == 0xaa)                                    \
        TXWRITE(z, es_base + lo16(edi), a);                                    \
      if ((kind) != 0xac)                                                      \
        SET16(edi, edi + s->df * (z));                                         \
      else                                                                     \
        eax = (eax & ~mask) | a;                                               \
      SET16(ecx, ecx - 1);                                                     \
      if ((kind) == 0xa6 || (kind) == 0xae) {                                  \
        cc_src = b;                                                            \
        cc_dst = a - b;                                                        \
        cc_op = OP_SUB + ((z) >> 1);                                           \
        if ((a == b) != (e))                                                   \
          break;                                                               \
      }                                                                        \
    }                                                                          \
  } while (0)
#undef REP_A4
#undef REP_A6
#undef REP_AA
#undef REP_AC
#undef REP_AE
#define REP_A4(z, seg, e, ip) RUN_REP_STRING(0xa4, z, seg, e, ip)
#define REP_A6(z, seg, e, ip) RUN_REP_STRING(0xa6, z, seg, e, ip)
#define REP_AA(z, seg, e, ip) RUN_REP_STRING(0xaa, z, seg, e, ip)
#define REP_AC(z, seg, e, ip) RUN_REP_STRING(0xac, z, seg, e, ip)
#define REP_AE(z, seg, e, ip) RUN_REP_STRING(0xae, z, seg, e, ip)
#undef NATIVE_STI
#define NATIVE_STI(ip)                                                         \
  do {                                                                         \
    COUNT(1);                                                                  \
    s->eflags |= 0x200u;                                                       \
  } while (0)
