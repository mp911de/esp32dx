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
    int (*control)(NeFrame *,N32,N32,N32);
};
enum {
    NE_ACCESS_BYTE = 1,
    NE_ACCESS_WORD = 2,
    NE_ACCESS_UPDATE_WORD = 258,
    NE_ACCESS_OPERAND_WORD = 259
};
enum {
    NE_CONTROL_CALL = 1,
    NE_CONTROL_INTERRUPT = 2,
    NE_CONTROL_RETURN = 3,
    NE_CONTROL_ENTER = 4,
    NE_CONTROL_SET_SEGMENT = 5,
    NE_CONTROL_ACCEPT = 6,
    NE_CONTROL_EXCEPTION = 7,
    NE_CONTROL_LOAD_FAR_POINTER = 8,
    NE_CONTROL_COPY_WORDS = 9,
    NE_CONTROL_COMPARE_BYTES = 10,
    NE_CONTROL_JUMP = 11,
    NE_CONTROL_JUMP_INDIRECT = 12,
    NE_CONTROL_ACCEPT_IF_ONE = 13,
    NE_CONTROL_CALL_INDIRECT = 14,
    NE_CONTROL_STRING = 15
};
typedef enum {
    NE_STEP_FAULT = -1,
    NE_STEP_NOT_TRANSLATED = 0,
    NE_STEP_COPY_BACK = 1,
    NE_STEP_DONE_BY_CONTROL = 2
} NeStep;
NeStep ne_native(NeFrame *,const unsigned char *,N32);
#endif
