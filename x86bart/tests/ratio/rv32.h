static u32 sx(u32 v, int bits) {
  u32 sign = 1u << (bits - 1);
  return (v ^ sign) - sign;
}
#include "rv32c.h"
static u32 expanded[65536];
static u32 run(u32 pc, u32 label, u32 limit) {
  u32 x[32] = {0};
  u32 n = 0;
  x[1] = END;
  x[2] = STK + sizeof stk - 64;
  x[10] = ST;
  x[11] = label;
  while (pc != END) {
    if (pc - SVC < 60 && !(pc & 3)) {
      if (x[1] - SLOT >= size && x[1] != END)
        reject("service return", x[1]);
      service((pc - SVC) / 4, x);
      pc = x[1];
      continue;
    }
    if (pc - SLOT > size - 4 || (pc & 1))
      reject("pc", pc);
    u32 v;
    memcpy(&v, img + (pc - SLOT), 4);
    if (++n > limit)
      reject("instruction limit", pc);
    u32 len = 4;
    if ((v & 3) != 3) {
      v = expanded[v & 65535];
      len = 2;
    }
    u32 rd = v >> 7 & 31, f = v >> 12 & 7, a = x[v >> 15 & 31],
        b = x[v >> 20 & 31], nx = pc + len, to = 0, h = v >> 25;
    switch (v & 127) {
    case 0x37:
      to = v & 0xfffff000u;
      break;
    case 0x17:
      to = pc + (v & 0xfffff000u);
      break;
    case 0x13:
    case 0x33: {
      int im = (v & 127) == 0x13;
      u32 y = im ? sx(v >> 20, 12) : b;
      if (im ? (f == 1 && h) || (f == 5 && h && h != 32)
             : h > 1 && !(h == 32 && (f == 0 || f == 5)))
        reject("alu", v);
      if (!im && h == 1) {
        switch (f) {
        case 0:
          to = a * b;
          break;
        case 1:
          to = (u64)((s64)(s32)a * (s64)(s32)b) >> 32;
          break;
        case 2:
          to = (u64)((s64)(s32)a * (s64)(u64)b) >> 32;
          break;
        case 3:
          to = (u64)a * b >> 32;
          break;
        case 4:
          to = !b                             ? ~0u
               : a == 0x80000000u && b == ~0u ? a
                                              : (u32)((s32)a / (s32)b);
          break;
        case 5:
          to = b ? a / b : ~0u;
          break;
        case 6:
          to = !b                             ? a
               : a == 0x80000000u && b == ~0u ? 0
                                              : (u32)((s32)a % (s32)b);
          break;
        default:
          to = b ? a % b : a;
          break;
        }
      } else
        switch (f) {
        case 0:
          to = !im && h == 32 ? a - y : a + y;
          break;
        case 1:
          to = a << (y & 31);
          break;
        case 2:
          to = (s32)a < (s32)y;
          break;
        case 3:
          to = a < y;
          break;
        case 4:
          to = a ^ y;
          break;
        case 5:
          to = h == 32 ? (u32)((s32)a >> (y & 31)) : a >> (y & 31);
          break;
        case 6:
          to = a | y;
          break;
        default:
          to = a & y;
          break;
        }
      break;
    }
    case 0x63: {
      if (f == 2 || f == 3)
        reject("branch", v);
      int t = f == 0   ? a == b
              : f == 1 ? a != b
              : f == 4 ? (s32)a < (s32)b
              : f == 5 ? (s32)a >= (s32)b
              : f == 6 ? a < b
                       : a >= b;
      if (t)
        nx = pc + sx((v >> 31) << 12 | (v >> 7 & 1) << 11 |
                         (v >> 25 & 63) << 5 | (v >> 8 & 15) << 1,
                     13);
      rd = 0;
      break;
    }
    case 0x6f:
      to = nx;
      nx = pc + sx((v >> 31) << 20 | (v & 0xff000u) | (v >> 20 & 1) << 11 |
                       (v >> 21 & 1023) << 1,
                   21);
      break;
    case 0x67:
      if (f)
        reject("jalr", v);
      to = nx;
      nx = (a + sx(v >> 20, 12)) & ~1u;
      break;
    case 0x03: {
      if (f == 3 || f > 5)
        reject("width", v);
      u32 ad = a + sx(v >> 20, 12), wd = 1u << (f & 3);
      u8 *p = address(ad, wd, 0);
      memcpy(&to, p, wd);
      if (f < 2)
        to = sx(to, wd * 8);
      break;
    }
    case 0x23: {
      if (f > 2)
        reject("width", v);
      u32 ad = a + sx(v >> 25 << 5 | (v >> 7 & 31), 12), wd = 1u << f;
      u8 *p = address(ad, wd, 1);
      memcpy(p, &b, wd);
      rd = 0;
      break;
    }
    default:
      reject("opcode", v);
    }
    if (rd)
      x[rd] = to;
    pc = nx;
  }
  rv += n;
  return x[10];
}
