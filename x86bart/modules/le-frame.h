#ifndef LE_FRAME_H
#define LE_FRAME_H
#include <stdint.h>
typedef uint32_t N32;
typedef struct LeFrame LeFrame;
struct LeFrame {
    N32 r[8], seg[6], ip, flags, stackmask, flagmask, a, b, c;
    void *cookie;
    int (*read)(LeFrame *, N32, N32, N32, N32 *);
    int (*write)(LeFrame *, N32, N32, N32, N32);
};
enum {
    LE_DECLINED, LE_DONE, LE_INT = 16, LE_IRET, LE_RETF, LE_CALLF, LE_JMPF, LE_LOADSEG, LE_STI, LE_POPF,
    LE_STRING, LE_IN, LE_OUT
};
enum { LE_HOLD = 256 };
int le_native(LeFrame *, const uint8_t *, N32);
#endif
