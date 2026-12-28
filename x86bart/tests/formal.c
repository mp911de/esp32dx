#include <assert.h>
#include "ir.h"

uint16_t nondet_word(void);
uint32_t nondet_address(void);

int main(void)
{
    uint16_t source = nondet_word();
    uint16_t target = nondet_word();
    uint16_t relative = nondet_word();
    uint16_t ip = nondet_word();
    uint32_t next = nondet_address();
    __CPROVER_assume(source + relative <= UINT16_MAX);

    unsigned start = (source + relative) * 16 + ip;
    IrBlock block = {
        .kind = IR_INTERP,
        .key = ((uint32_t)(source + relative) << 16) | ip,
        .next = next,
    };
    Ir ir = {
        .addressing = IR_MARKED, .base = source, .lo = start, .hi = start + 1,
        .block = &block, .nblock = 1,
    };
    char error[128];
    bool accepted = ir_bind_base(&ir, target, error, sizeof error);
    assert(accepted == (target + relative <= UINT16_MAX));
    if (accepted) {
        assert(ir.lo == (target + relative) * 16 + ip && ir.hi == ir.lo + 1);
        assert(ir.addressing == IR_FIXED && !ir.base);
        assert((block.key >> 16) == target + relative);
        assert((uint16_t)block.key == ip);
        assert((uint16_t)block.next == (uint16_t)next);
        assert((uint16_t)((block.next >> 16) - target) == (uint16_t)((next >> 16) - source));
    }
}
