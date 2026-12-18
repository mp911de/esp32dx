#ifndef NE_NATIVE_ABI_H
#define NE_NATIVE_ABI_H
#include <stdint.h>
typedef uint32_t N32;
typedef struct NeFrame NeFrame;
struct NeFrame {
    N32 r[8],seg[6],ip,flags,stackmask;
    void *cookie;
    int (*read)(NeFrame *,N32,N32,N32,N32 *);
    int (*write)(NeFrame *,N32,N32,N32,N32);
    int (*transfer)(NeFrame *,N32,N32,N32);
};
int ne_native(NeFrame *,const unsigned char *,N32);
#endif
