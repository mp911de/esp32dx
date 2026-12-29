#include <assert.h>
#include "aot_gen.h"
#include "aot_overlap.h"

u16 nondet_word(void);
u32 nondet_any(void);

int main(void)
{
    u32 base = 16u * nondet_word(), di = nondet_word();
    u32 count = nondet_word(), iteration = nondet_word();
    u32 width = nondet_any(), byte = nondet_any();
    __CPROVER_assume(width == 1 || width == 2 || width == 4);
    __CPROVER_assume(iteration < count && byte < width);
    s32 df = nondet_any() ? 1 : -1;
    u32 distance = iteration * width;
    u16 offset = df == 1 ? di + distance : di - distance;
    u32 bytes, from = aot_rep_range(df, base, di, count, width, &bytes);
    assert(base + offset + byte - from < bytes);
}
