#include <assert.h>
#include "aot_gen.h"

u16 nondet_word(void);
u32 nondet_any(void);

int main(void)
{
    u32 base = 16u * nondet_word(), di = nondet_word();
    u32 count = nondet_word(), iteration = nondet_word();
    u32 width = nondet_any(), byte = nondet_any();
    __CPROVER_assume(width == 1 || width == 2 || width == 4);
    __CPROVER_assume(iteration < count && byte < width);
    AotState s = {.df = nondet_any() ? 1 : -1, .code_n = 1};
    u32 distance = iteration * width;
    u16 offset = s.df == 1 ? di + distance : di - distance;
    s.code_lo = base + offset + byte;
    assert(aot_rep_overlaps(&s, base, di, count * width, width));
}
